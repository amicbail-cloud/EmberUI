#include "Icons.h"

#include "Inventory.h"
#include "Picture.h"
#include "Settings.h"

#include <d3d11.h>

#include <array>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <set>
#include <thread>

namespace
{
	constexpr auto kFolder = "Data/SKSE/Plugins/EmberUI/Pictures";
	constexpr int  kLoadFrames = 240;   // how long a model gets to load
	constexpr int  kSettle = 4;         // frames for an item's textures to arrive
	constexpr int  kSettleMagic = 12;   // and for a spell's effect to get going
	constexpr int  kGiveUp = 8;         // failures in a row, with nothing ever drawn, before stopping
	constexpr int  kLogged = 12;        // how many attempts are described in the log

	enum class State
	{
		kLooking,  // being read from disk
		kWanted,   // to be photographed
		kTaken,    // being cut out and saved
		kReady,
		kFailed
	};

	struct Entry
	{
		State       state = State::kLooking;
		bool        soon = false;  // the HUD or wheel wants it, so it goes first
		bool        magic = false;
		std::string file;  // empty for things made in this game, whose ids mean nothing in another
		std::string text;  // the finished picture, ready for the page
	};

	struct Job
	{
		RE::FormID        id = 0;
		std::string       file;
		int               side = 0;
		std::vector<std::uint8_t> black, white;  // what was drawn; empty means look on disk
		std::uint32_t     round = 0;
	};

	// Shared with the worker thread.
	std::mutex                            lock;
	std::condition_variable               wake;
	std::unordered_map<RE::FormID, Entry> entries;
	std::deque<RE::FormID>                wanted;
	std::deque<Job>                       jobs;
	std::uint32_t                         round_ = 0;  // goes up when everything is forgotten, so late work is dropped
	bool                                  worked = false;
	bool                                  stopped = false;
	int                                   failures = 0;
	int                                   logged = 0;

	// The game's own thread only.
	std::array<std::function<bool(const std::string&)>, icons::kPages> give;
	std::array<std::set<RE::FormID>, icons::kPages>                    asked, sent;

	// ---- the worker: disk, cutting out and packing, away from the game's thread

	std::string ReadFile(const std::string& a_file)
	{
		std::ifstream file(std::filesystem::path(kFolder) / a_file, std::ios::binary);
		return file ? std::string(std::istreambuf_iterator<char>(file), {}) : std::string{};
	}

	void WriteFile(const std::string& a_file, const std::string& a_bytes)
	{
		std::error_code ec;
		std::filesystem::create_directories(kFolder, ec);
		std::ofstream file(std::filesystem::path(kFolder) / a_file, std::ios::binary | std::ios::trunc);
		file.write(a_bytes.data(), static_cast<std::streamsize>(a_bytes.size()));
	}

	void Finish(const Job& a_job, const std::string& a_png)
	{
		auto text = picture::Base64(a_png);
		std::scoped_lock guard(lock);
		const auto       found = entries.find(a_job.id);
		if (a_job.round == round_ && found != entries.end()) {
			found->second.text = std::move(text);
			found->second.state = State::kReady;
		}
	}

	void Work()
	{
		for (;;) {
			Job job;
			{
				std::unique_lock guard(lock);
				wake.wait(guard, []() { return !jobs.empty(); });
				job = std::move(jobs.front());
				jobs.pop_front();
			}

			if (job.black.empty()) {
				const auto png = job.file.empty() ? std::string{} : ReadFile(job.file);
				if (picture::Whole(png)) {
					Finish(job, png);
					continue;
				}
				std::scoped_lock guard(lock);
				const auto       found = entries.find(job.id);
				if (job.round == round_ && found != entries.end()) {
					found->second.state = State::kWanted;
					wanted.push_back(job.id);
				}
				continue;
			}

			auto       cut = picture::CutOut(job.black, job.white, job.side);
			const bool good = !cut.rgba.empty();
			if (good) {
				picture::Brighten(cut.rgba);
			}
			const auto png = good ? picture::Png(cut.rgba) : std::string{};
			if (good) {
				Finish(job, png);
			}
			std::scoped_lock guard(lock);
			if (job.round != round_) {
				continue;
			}
			if (logged < kLogged) {
				++logged;
				logger::info("Picture {:08X}: {}, {} pixels found in a square of {}, clipped {}", job.id, good ? "made" : "nothing drawn",
					cut.covered, job.side, cut.clipped);
			}
			if (good) {
				worked = true;
				failures = 0;
				if (!job.file.empty()) {
					WriteFile(job.file, png);
				}
			} else {
				if (const auto found = entries.find(job.id); found != entries.end()) {
					found->second.state = State::kFailed;
				}
				if (++failures >= kGiveUp && !worked && !stopped) {
					stopped = true;
					logger::warn("Pictures: the game drew nothing {} times, so they are off until it is restarted. Line icons are used.", failures);
				}
			}
		}
	}

	// ---- the item that brought the game down, if one did
	//
	// A broken model in a mod can crash the game as it loads. Its name is written down before it is loaded
	// and wiped once it has been drawn, so a name still there at the next start is left out from then on.
	// The idea is Elerium UI's.

	constexpr auto kTryingFile = "Data/SKSE/Plugins/EmberUI/picture-in-progress.txt";
	constexpr auto kSkipFile = "Data/SKSE/Plugins/EmberUI/pictures-to-skip.txt";

	std::FILE*            trying = nullptr;
	std::set<std::string> skipped;  // the game's own thread only

	void Note(const std::string& a_file)
	{
		if (trying) {
			std::fseek(trying, 0, SEEK_SET);
			std::fputs(std::format("{:<40}\n", a_file).c_str(), trying);
			std::fflush(trying);
		}
	}

	void ReadSkipped()
	{
		std::error_code ec;
		std::filesystem::create_directories(std::filesystem::path(kTryingFile).parent_path(), ec);
		const auto word = [](std::istream& a_from) {
			std::string text;
			a_from >> text;
			return text;
		};
		{
			std::ifstream last(kTryingFile);
			if (const auto name = word(last); !name.empty()) {
				logger::warn("Pictures: the game stopped while drawing {}, so it is left out from now on", name);
				std::ofstream(kSkipFile, std::ios::app) << name << '\n';
			}
		}
		std::ifstream list(kSkipFile);
		for (auto name = word(list); !name.empty(); name = word(list)) {
			skipped.insert(name);
		}
		if (fopen_s(&trying, kTryingFile, "wb") != 0) {
			trying = nullptr;
		}
	}

	// ---- the game's item stage
	//
	// Inventory3DManager is the stage the game's own menus show items on. How to use it safely was learned
	// from Elerium UI (AlhimikPh, GPL-3.0) and Grid Inventory (skypia0147, GPL-3.0 with a modding exception,
	// after Modex by patchulidev), which found out by crashing:
	//  - it draws nothing unless the game is paused;
	//  - it must never be ended while a model is loading, nor straight after unloading one;
	//  - the game's menus end it for everybody, so it is only ours while the reference we made is still there;
	//  - it holds seven models and only gives the places back when ended;
	//  - two things that share a model file share a place.

	RE::TESObjectREFR*                              stage = nullptr;  // the reference our own Begin3D made
	RE::TESBoundObject*                             loaded = nullptr;
	RE::TESBoundObject*                             previous = nullptr;  // what was on before it
	std::string                                     loadedModel;
	std::set<std::string>                           staged;  // model files brought on since it was begun
	bool                                            ending = false;

	const char* ModelOf(RE::TESBoundObject* a_object)
	{
		const char* path = nullptr;
		if (const auto* armor = a_object->As<RE::TESObjectARMO>()) {
			path = armor->worldModels[0].GetModel();
			if (!path || !*path) {
				path = armor->worldModels[1].GetModel();
			}
		} else if (const auto* model = skyrim_cast<RE::TESModel*>(a_object)) {
			path = model->GetModel();
		}
		return path && *path ? path : nullptr;
	}

	// Anything else (a levelled item, for one) can crash the game as it loads.
	bool CanShow(RE::TESBoundObject* a_object)
	{
		switch (a_object->GetFormType()) {
		case RE::FormType::Weapon:
		case RE::FormType::Armor:
		case RE::FormType::Ammo:
		case RE::FormType::Misc:
		case RE::FormType::AlchemyItem:
		case RE::FormType::Ingredient:
		case RE::FormType::Book:
		case RE::FormType::Scroll:
		case RE::FormType::KeyMaster:
		case RE::FormType::SoulGem:
		case RE::FormType::Light:
		case RE::FormType::Apparatus:
		case RE::FormType::Static:  // what a spell or shout shows in the magic menu
		case RE::FormType::MovableStatic:
			return ModelOf(a_object) != nullptr;
		default:
			return false;
		}
	}

	bool Ours(RE::Inventory3DManager* a_manager) { return stage && a_manager->tempRef == stage; }

	void Disown()
	{
		stage = nullptr;
		loaded = nullptr;
		previous = nullptr;
		loadedModel.clear();
		staged.clear();
		ending = false;
	}

	bool Settled(RE::Inventory3DManager* a_manager)
	{
		auto& data = a_manager->GetRuntimeData();
		if (data.loadTask) {
			return false;
		}
		for (const auto& model : data.loadedModels) {
			if (!model.spModel || model.spModel->worldBound.radius <= 0.0f || !model.itemBase || !model.modelObj) {
				return false;
			}
		}
		return true;
	}

	// Ends our stage if that can be done now. Otherwise it is tried again next frame.
	bool EndStage(RE::Inventory3DManager* a_manager)
	{
		if (stage && !Ours(a_manager)) {
			logger::info("Pictures: one of the game's menus has ended our stage");
			Disown();
		}
		if (!stage) {
			return true;
		}
		if (!Settled(a_manager)) {
			ending = true;
			return false;
		}
		a_manager->End3D();
		Disown();
		return true;
	}

	bool BeginStage(RE::Inventory3DManager* a_manager)
	{
		if (Ours(a_manager)) {
			return true;
		}
		Disown();
		if (a_manager->tempRef) {
			return false;  // someone else's
		}
		a_manager->Begin3D(RE::INTERFACE_LIGHT_SCHEME::kInventory);
		stage = a_manager->tempRef;
		return stage != nullptr;
	}

	// Brings something on. False if the stage has to be cleared first and can't be yet.
	bool Bring(RE::Inventory3DManager* a_manager, RE::TESBoundObject* a_object)
	{
		std::string path = ModelOf(a_object);
		std::ranges::transform(path, path.begin(), [](char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c + 32) : a_c; });
		if (loaded && path == loadedModel) {
			return true;  // the same model is already there
		}
		// A model that was on earlier comes back empty, so the stage is begun afresh for it.
		if (a_manager->GetRuntimeData().loadedModels.size() >= 5 || staged.contains(path)) {
			if (!EndStage(a_manager) || !BeginStage(a_manager)) {
				return false;
			}
		}
		a_manager->UnloadInventoryItem();
		a_manager->LoadInventoryItem(a_object, nullptr);
		previous = std::exchange(loaded, a_object);
		loadedModel = path;
		staged.insert(std::move(path));
		return true;
	}

	RE::NiAVObject* Model(RE::Inventory3DManager* a_manager)
	{
		auto& data = a_manager->GetRuntimeData();
		for (const auto& model : data.loadedModels) {
			if (model.spModel && (model.itemBase == loaded || model.modelObj == loaded)) {
				return model.spModel->worldBound.radius > 0.0f ? model.spModel.get() : nullptr;
			}
		}
		// Some things arrive under another name. With nothing still loading, the newest is the one asked for.
		if (!data.loadTask && !data.loadedModels.empty()) {
			const auto& last = data.loadedModels.back();
			const bool  old = previous && (last.itemBase == previous || last.modelObj == previous);
			if (!old && last.spModel && last.spModel->worldBound.radius > 0.0f) {
				return last.spModel.get();
			}
		}
		return nullptr;
	}

	// Where a model is on the screen and how big, in pixels. After Elerium UI and Grid Inventory.
	struct Spot
	{
		float x = 0.0f, y = 0.0f, radius = 0.0f;
		float acrossX = 0.0f, acrossY = 0.0f;  // game units to a pixel
	};

	bool Locate(RE::NiAVObject* a_model, Spot& a_out)
	{
		const auto* scene = RE::UI3DSceneManager::GetSingleton();
		const auto  screen = RE::BSGraphics::Renderer::GetScreenSize();
		if (!scene || screen.width == 0 || screen.height == 0) {
			return false;
		}
		const auto& view = scene->viewFrustum;
		const float depth = a_model->local.translate.y;
		const float left = -view.fLeft * depth, bottom = -view.fBottom * depth;
		a_out.acrossX = (-view.fRight * depth - left) / static_cast<float>(screen.width);
		a_out.acrossY = (-view.fTop * depth - bottom) / static_cast<float>(screen.height);
		if (std::abs(a_out.acrossX) < 1e-6f || std::abs(a_out.acrossY) < 1e-6f) {
			return false;
		}
		const auto& bound = a_model->worldBound;
		a_out.x = -(bound.center.x + left) / a_out.acrossX;
		a_out.y = -(bound.center.z + bottom) / a_out.acrossY;
		a_out.radius = bound.radius / std::abs(a_out.acrossX);
		return std::isfinite(a_out.x) && std::isfinite(a_out.y) && std::isfinite(a_out.radius);
	}

	// Moves the model to the middle of the screen, where there is most room round it.
	void Centre(RE::NiAVObject* a_model)
	{
		RE::NiUpdateData update;
		a_model->Update(update);
		Spot       spot;
		const auto screen = RE::BSGraphics::Renderer::GetScreenSize();
		if (Locate(a_model, spot)) {
			a_model->local.translate.x -= (static_cast<float>(screen.width) * 0.5f - spot.x) * spot.acrossX;
			a_model->local.translate.z -= (static_cast<float>(screen.height) * 0.5f - spot.y) * spot.acrossY;
			a_model->Update(update);
		}
	}

	// ---- reading what the game draws

	template <class T>
	void Free(T*& a_thing)
	{
		if (a_thing) {
			a_thing->Release();
			a_thing = nullptr;
		}
	}

	enum class Order
	{
		kNone,
		kRgba,
		kBgra,
		kTen  // ten bits a colour
	};

	Order OrderOf(DXGI_FORMAT a_format)
	{
		switch (a_format) {
		case DXGI_FORMAT_R8G8B8A8_TYPELESS:
		case DXGI_FORMAT_R8G8B8A8_UNORM:
		case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
			return Order::kRgba;
		case DXGI_FORMAT_B8G8R8A8_TYPELESS:
		case DXGI_FORMAT_B8G8R8A8_UNORM:
		case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
		case DXGI_FORMAT_B8G8R8X8_TYPELESS:
		case DXGI_FORMAT_B8G8R8X8_UNORM:
		case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
			return Order::kBgra;
		case DXGI_FORMAT_R10G10B10A2_TYPELESS:
		case DXGI_FORMAT_R10G10B10A2_UNORM:
			return Order::kTen;
		default:
			return Order::kNone;
		}
	}

	struct Graphics
	{
		ID3D11Device*           device = nullptr;
		ID3D11DeviceContext*    context = nullptr;
		ID3D11RenderTargetView* window = nullptr;
	};

	Graphics Card()
	{
		auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
		if (!renderer) {
			return {};
		}
		auto& data = renderer->GetRuntimeData();
		return { reinterpret_cast<ID3D11Device*>(data.forwarder), reinterpret_cast<ID3D11DeviceContext*>(data.context),
			reinterpret_cast<ID3D11RenderTargetView*>(data.renderWindows[0].renderView) };
	}

	ID3D11Texture2D*     kept = nullptr;  // the whole screen as it was
	ID3D11Texture2D*     black = nullptr;
	ID3D11Texture2D*     white = nullptr;
	D3D11_TEXTURE2D_DESC screenDesc{};
	int                  most = 0;  // the largest square that can be read
	int                  side = 0;  // the square read this time
	bool                 unreadable = false;

	void DropTextures()
	{
		Free(kept);
		Free(black);
		Free(white);
		screenDesc = {};
	}

	bool MakeTextures(ID3D11Device* a_device, const D3D11_TEXTURE2D_DESC& a_screen)
	{
		if (kept && screenDesc.Width == a_screen.Width && screenDesc.Height == a_screen.Height && screenDesc.Format == a_screen.Format) {
			return true;
		}
		DropTextures();
		if (a_screen.SampleDesc.Count != 1 || OrderOf(a_screen.Format) == Order::kNone) {
			unreadable = true;
			logger::warn("Pictures: the screen's format ({}, {} samples) can't be read, so line icons are used", static_cast<int>(a_screen.Format),
				a_screen.SampleDesc.Count);
			return false;
		}
		most = static_cast<int>(std::min(a_screen.Width, a_screen.Height)) * 9 / 10;
		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = a_screen.Width;
		desc.Height = a_screen.Height;
		desc.MipLevels = desc.ArraySize = 1;
		desc.Format = a_screen.Format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		bool good = SUCCEEDED(a_device->CreateTexture2D(&desc, nullptr, &kept));
		desc.Width = desc.Height = static_cast<UINT>(most);
		desc.Usage = D3D11_USAGE_STAGING;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		good = good && SUCCEEDED(a_device->CreateTexture2D(&desc, nullptr, &black)) && SUCCEEDED(a_device->CreateTexture2D(&desc, nullptr, &white));
		if (!good) {
			DropTextures();
			return false;
		}
		screenDesc = a_screen;
		logger::info("Pictures: reading from {}x{}, format {}", a_screen.Width, a_screen.Height, static_cast<int>(a_screen.Format));
		return true;
	}

	// Draws the stage, then puts the screen back as it was, all before anyone sees it. With a model given, it
	// is drawn once over black and once over white, and a square round it is copied out each time.
	bool Draw(RE::Inventory3DManager* a_manager, const Graphics& a_card, RE::NiAVObject* a_model)
	{
		// What is bound now is what menus are drawn to. With an upscaler that is not the window itself.
		ID3D11RenderTargetView* view = nullptr;
		a_card.context->OMGetRenderTargets(1, &view, nullptr);
		if (!view && a_card.window) {
			view = a_card.window;
			view->AddRef();
		}
		if (!view) {
			return false;
		}
		ID3D11Resource*  resource = nullptr;
		ID3D11Texture2D* screen = nullptr;
		view->GetResource(&resource);
		if (resource) {
			resource->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&screen));
			resource->Release();
		}
		D3D11_TEXTURE2D_DESC desc{};
		if (screen) {
			screen->GetDesc(&desc);
		}
		if (!screen || !MakeTextures(a_card.device, desc)) {
			Free(screen);
			Free(view);
			return false;
		}

		D3D11_BOX box{};
		bool      good = true;
		if (a_model) {
			Spot       spot;
			const auto size = RE::BSGraphics::Renderer::GetScreenSize();
			good = Locate(a_model, spot);
			if (good) {
				const float scale = static_cast<float>(desc.Height) / static_cast<float>(size.height);
				side = std::clamp(static_cast<int>(spot.radius * 2.16f * scale), 16, most);
				const auto edge = [&](float a_middle, UINT a_room) {
					return static_cast<UINT>(std::clamp(static_cast<int>(a_middle) - side / 2, 0, static_cast<int>(a_room) - side));
				};
				box.left = edge(spot.x * static_cast<float>(desc.Width) / static_cast<float>(size.width), desc.Width);
				box.top = edge(spot.y * scale, desc.Height);
				box.right = box.left + static_cast<UINT>(side);
				box.bottom = box.top + static_cast<UINT>(side);
				box.back = 1;
			}
		}
		if (good) {
			a_card.context->CopyResource(kept, screen);
			if (a_model) {
				for (const bool light : { false, true }) {
					const float shade = light ? 1.0f : 0.0f;
					const float colour[4]{ shade, shade, shade, 0.0f };
					a_card.context->ClearRenderTargetView(view, colour);
					a_manager->Render();
					a_card.context->CopySubresourceRegion(light ? white : black, 0, 0, 0, 0, screen, 0, &box);
				}
			} else {
				a_manager->Render();
			}
			a_card.context->CopyResource(screen, kept);
		}
		Free(screen);
		Free(view);
		return good;
	}

	bool Fetch(ID3D11DeviceContext* a_context, ID3D11Texture2D* a_copy, std::vector<std::uint8_t>& a_out, bool a_wait)
	{
		D3D11_MAPPED_SUBRESOURCE map{};
		if (!a_copy || FAILED(a_context->Map(a_copy, 0, D3D11_MAP_READ, a_wait ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &map))) {
			return false;
		}
		const auto order = OrderOf(screenDesc.Format);
		const auto across = static_cast<std::size_t>(side);
		a_out.resize(across * across * 4);
		for (std::size_t y = 0; y < across; ++y) {
			const auto* from = static_cast<const std::uint8_t*>(map.pData) + map.RowPitch * y;
			auto*       to = a_out.data() + across * 4 * y;
			if (order == Order::kRgba) {
				std::memcpy(to, from, across * 4);
				continue;
			}
			for (std::size_t x = 0; x < across; ++x, from += 4, to += 4) {
				if (order == Order::kBgra) {
					to[0] = from[2];
					to[1] = from[1];
					to[2] = from[0];
				} else {
					std::uint32_t all = 0;
					std::memcpy(&all, from, 4);
					to[0] = static_cast<std::uint8_t>(all >> 2);
					to[1] = static_cast<std::uint8_t>(all >> 12);
					to[2] = static_cast<std::uint8_t>(all >> 22);
				}
				to[3] = 255;
			}
		}
		a_context->Unmap(a_copy, 0);
		return true;
	}

	// ---- one thing at a time, over several frames

	enum class Phase
	{
		kIdle,
		kBringing,  // waiting for the stage and the model
		kSettling,
		kReading
	};

	Phase      phase = Phase::kIdle;
	int        frames = 0;
	RE::FormID current = 0;
	bool       brought = false;
	bool       effect = false;  // the current one is a spell or shout

	void Rest()
	{
		phase = Phase::kIdle;
		frames = 0;
		current = 0;
		brought = false;
	}

	void Fail(const char* a_why)
	{
		{
			std::scoped_lock guard(lock);
			if (const auto found = entries.find(current); found != entries.end()) {
				found->second.state = State::kFailed;
			}
			if (logged < kLogged) {
				++logged;
				logger::info("Picture {:08X}: {}", current, a_why);
			}
		}
		Note({});
		Rest();
	}

	// Our screen has closed, or another menu has come up: what was under way is done again another time.
	void PutBack()
	{
		if (phase != Phase::kIdle) {
			std::scoped_lock guard(lock);
			if (const auto found = entries.find(current); found != entries.end() && found->second.state == State::kWanted) {
				wanted.push_front(current);
			}
		}
		if (phase != Phase::kIdle) {
			Note({});
		}
		Rest();
	}

	// What the HUD and wheel are waiting for comes first.
	RE::FormID Next()
	{
		std::scoped_lock guard(lock);
		if (stopped || unreadable) {
			return 0;
		}
		for (const bool soon : { true, false }) {
			for (auto it = wanted.begin(); it != wanted.end(); ++it) {
				const auto found = entries.find(*it);
				if (found != entries.end() && found->second.soon == soon) {
					const auto id = *it;
					wanted.erase(it);
					return id;
				}
			}
		}
		return 0;
	}

	void Step()
	{
		auto* ui = RE::UI::GetSingleton();
		auto* manager = RE::Inventory3DManager::GetSingleton();
		if (!ui || !manager) {
			return;
		}
		// Only behind one of our own screens: the stage draws nothing unless the game is paused, and there
		// nothing else wants it.
		const auto card = Card();
		if (!Settings::Get().itemPictures || !inventory::IsOpen() || !ui->GameIsPaused() || !card.device || !card.context) {
			PutBack();
			if (stage) {
				EndStage(manager);
			}
			DropTextures();
			return;
		}
		if (stage && !Ours(manager)) {
			PutBack();
			EndStage(manager);
		}
		if (ending && !EndStage(manager)) {
			Draw(manager, card, nullptr);  // a load under way only finishes when the stage is drawn
			return;
		}

		if (phase == Phase::kIdle) {
			current = Next();
			if (!current) {
				return;
			}
			phase = Phase::kBringing;
			frames = 0;
			brought = false;
		}
		auto* form = RE::TESForm::LookupByID(current);
		auto* object = form ? form->As<RE::TESBoundObject>() : nullptr;
		if (!object) {
			Fail("no longer exists");
			return;
		}

		switch (phase) {
		case Phase::kBringing:
			{
				if (++frames > kLoadFrames) {
					Fail(brought ? "its model did not load" : "the game's item stage was not free");
					break;
				}
				if (!brought) {
					{
						std::scoped_lock guard(lock);
						const auto       found = entries.find(current);
						effect = found != entries.end() && found->second.magic;
						if (found != entries.end()) {
							Note(found->second.file);
						}
					}
					if (!BeginStage(manager) || !Bring(manager, object)) {
						if (stage && ending) {
							Draw(manager, card, nullptr);
						}
						break;
					}
					brought = true;
				}
				if (Model(manager)) {
					phase = Phase::kSettling;
					frames = 0;
				} else {
					// A load asked for just as the stage was begun can be dropped, so it is asked for again.
					if (auto& data = manager->GetRuntimeData(); data.loadedModels.empty() && !data.loadTask) {
						manager->LoadInventoryItem(object, nullptr);
					}
					Draw(manager, card, nullptr);
				}
				break;
			}

		case Phase::kSettling:
			{
				auto* model = Model(manager);
				if (!model) {
					Fail("its model went away");
					break;
				}
				Centre(model);
				if (++frames < (effect ? kSettleMagic : kSettle)) {
					Draw(manager, card, nullptr);
				} else if (Draw(manager, card, model)) {
					phase = Phase::kReading;
					frames = 0;
				} else {
					Fail("the screen could not be read");
				}
				break;
			}

		case Phase::kReading:
			{
				// The card is given a few frames to finish, so the game does not wait for it.
				const bool wait = ++frames > 6;
				Job        job;
				if (!Fetch(card.context, white, job.white, wait) || !Fetch(card.context, black, job.black, wait)) {
					if (wait) {
						Fail("the drawing could not be read back");
					}
					break;
				}
				std::scoped_lock guard(lock);
				if (const auto found = entries.find(current); found != entries.end()) {
					found->second.state = State::kTaken;
					job.id = current;
					job.file = found->second.file;
					job.side = side;
					job.round = round_;
					jobs.push_back(std::move(job));
					wake.notify_one();
				}
				Note({});
				Rest();
				break;
			}

		default:
			break;
		}
	}

	// Hands each page the pictures it asked for, a few at a time.
	void Deliver()
	{
		for (int page = 0; page < icons::kPages; ++page) {
			if (!give[page] || asked[page].empty()) {
				continue;
			}
			std::string             list;
			std::vector<RE::FormID> going;
			{
				std::scoped_lock guard(lock);
				for (const auto id : asked[page]) {
					const auto found = entries.find(id);
					if (found != entries.end() && found->second.state == State::kReady) {
						list += std::format(R"({}"{:08X}":"{}")", list.empty() ? "" : ",", id, found->second.text);
						going.push_back(id);
						if (going.size() >= 8) {
							break;
						}
					}
				}
			}
			if (!going.empty() && give[page]("{" + list + "}")) {
				for (const auto id : going) {
					asked[page].erase(id);
					sent[page].insert(id);
				}
			}
		}
	}

	// Nothing to see: it is only here because the game draws items from within a menu's own drawing step.
	class Studio : public RE::IMenu
	{
	public:
		static constexpr auto NAME = "EmberUIPictures";

		Studio()
		{
			menuFlags.set(RE::UI_MENU_FLAGS::kAlwaysOpen, RE::UI_MENU_FLAGS::kRequiresUpdate, RE::UI_MENU_FLAGS::kAllowSaving,
				RE::UI_MENU_FLAGS::kCustomRendering, RE::UI_MENU_FLAGS::kAdvancesUnderPauseMenu, RE::UI_MENU_FLAGS::kRendersUnderPauseMenu);
			inputContext = Context::kNone;
			depthPriority = 0;
		}

		static RE::IMenu* Create() { return new Studio(); }

		void PostDisplay() override
		{
			Step();
			Deliver();
		}
	};

	// The same in every game and load order: which plugin it came from, and its number there.
	std::string FileFor(RE::TESForm* a_form)
	{
		const auto* plugin = a_form->GetFile(0);
		if (!plugin || a_form->IsDynamicForm()) {
			return {};
		}
		std::uint64_t hash = 14695981039346656037ull;
		for (const char c : std::string_view(plugin->fileName)) {
			hash = (hash ^ static_cast<std::uint8_t>(c >= 'A' && c <= 'Z' ? c + 32 : c)) * 1099511628211ull;
		}
		return std::format("{:016x}_{:06X}.png", hash, a_form->GetLocalFormID());
	}
}

namespace icons
{
	void Install()
	{
		auto* ui = RE::UI::GetSingleton();
		if (!ui) {
			return;
		}
		ReadSkipped();
		ui->Register(Studio::NAME, Studio::Create);
		std::thread(Work).detach();
	}

	void Attach(Page a_page, std::function<bool(const std::string&)> a_give) { give[a_page] = std::move(a_give); }

	void Tick()
	{
		static std::chrono::steady_clock::time_point last;
		const auto                                   now = std::chrono::steady_clock::now();
		auto*                                        ui = RE::UI::GetSingleton();
		if (!Settings::Get().itemPictures || !ui || now - last < 1s) {
			return;
		}
		last = now;
		if (!ui->IsMenuOpen(Studio::NAME)) {
			if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
				queue->AddMessage(RE::BSFixedString(Studio::NAME), RE::UI_MESSAGE_TYPE::kShow, nullptr);
			}
		}
	}

	void Reset()
	{
		PutBack();
		// Things made in play (brewed potions, for one) have numbers that mean something else in the next game.
		const auto made = [](RE::FormID a_id) { return a_id >= 0xFF000000; };
		for (int page = 0; page < kPages; ++page) {
			std::erase_if(asked[page], made);
			std::erase_if(sent[page], made);
		}
		std::scoped_lock guard(lock);
		std::erase_if(entries, [&](const auto& a_entry) { return made(a_entry.first); });
		std::erase_if(wanted, made);
		std::erase_if(jobs, [&](const Job& a_job) { return made(a_job.id); });
	}

	void Forget()
	{
		PutBack();
		skipped.clear();
		for (int page = 0; page < kPages; ++page) {
			asked[page].clear();
			sent[page].clear();
		}
		std::scoped_lock guard(lock);
		++round_;
		entries.clear();
		wanted.clear();
		jobs.clear();
		stopped = false;
		failures = 0;
		logged = 0;
		std::error_code ec;
		std::filesystem::remove_all(kFolder, ec);
		std::filesystem::remove(kSkipFile, ec);
		logger::info("Pictures: all forgotten, to be made again");
	}

	std::string Id(RE::TESForm* a_form, Page a_page)
	{
		if (!a_form || !Settings::Get().itemPictures) {
			return {};
		}
		// Spells and shouts have a model made for the magic menu, which many of them share.
		RE::TESBoundObject* object = nullptr;
		bool                magic = false;
		if (auto* shout = a_form->As<RE::TESShout>()) {
			object = static_cast<RE::BGSMenuDisplayObject*>(shout)->GetMenuDisplayObject();
			magic = true;
		} else if (auto* spell = a_form->Is(RE::FormType::Spell) ? a_form->As<RE::SpellItem>() : nullptr) {
			object = spell->GetMenuDisplayObject();
			magic = true;
		} else {
			object = a_form->As<RE::TESBoundObject>();
		}
		if (!object || !CanShow(object)) {
			return {};
		}

		const auto id = object->GetFormID();
		if (!sent[a_page].contains(id)) {
			asked[a_page].insert(id);
			const auto       file = FileFor(object);
			std::scoped_lock guard(lock);
			auto [found, fresh] = entries.try_emplace(id);
			found->second.soon = found->second.soon || a_page == kHud;
			if (fresh) {
				found->second.magic = magic;
				found->second.file = file;
				if (skipped.contains(file)) {
					found->second.state = State::kFailed;
					return std::format("{:08X}", id);
				}
				Job job;
				job.id = id;
				job.file = found->second.file;
				job.round = round_;
				jobs.push_back(std::move(job));
				wake.notify_one();
			}
		}
		return std::format("{:08X}", id);
	}
}
