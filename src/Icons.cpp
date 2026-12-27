#include "Icons.h"

#include "Character.h"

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
	constexpr int  kSettleMagic = 45;   // and for a spell's effect to fill out
	constexpr int  kTries = 3;          // blanks in a row, with nothing ever drawn, before the next way is tried
	constexpr int  kLogged = 24;        // how many attempts are described in the log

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
		bool        weapon = false;
		bool        magic = false;
		std::string file;  // empty for things made in this game, whose ids mean nothing in another
		std::string text;  // the finished picture, ready for the page
	};

	// One surface, read back after the stage was drawn over black and over white.
	struct Shot
	{
		const char*               from = "";
		int                       side = 0;
		std::vector<std::uint8_t> black, white;
	};

	// The ways of getting the game to draw, tried in turn until one works.
	enum Way : int
	{
		kPausing,  // from a menu that pauses the game itself, set up as Elerium UI's is: worked in the first play test
		kUnseen,   // from a menu that is always there, while something else pauses the game: drew nothing there
		kWays
	};
	constexpr std::array kWayNames{ "pausing", "always there" };

	struct Job
	{
		RE::FormID        id = 0;
		std::string       file;
		std::vector<Shot> shots;  // what was drawn; empty means look on disk
		bool              weapon = false;
		std::uint32_t     round = 0;
	};

	// Shared with the worker thread.
	std::mutex                            lock;
	std::condition_variable               wake;
	std::unordered_map<RE::FormID, Entry> entries;
	std::deque<RE::FormID>                wanted;
	std::deque<Job>                       jobs;
	std::uint32_t                         round_ = 0;  // goes up when everything is forgotten, so late work is dropped
	std::atomic_bool                      worked = false;
	std::atomic_int                       way = kPausing;
	std::atomic<const char*>              drawnTo = nullptr;  // the surface that turned out to have the drawing on it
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

			if (job.shots.empty()) {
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

			picture::Cut cut;
			std::string  seen;
			const char*  from = nullptr;
			for (const auto& shot : job.shots) {
				auto one = picture::CutOut(shot.black, shot.white, shot.side);
				seen += std::format("{}{} {} of {}x{}", seen.empty() ? "" : ", ", shot.from, one.covered, shot.side, shot.side);
				// Swords, axes and arrows lie across their pictures; of other things, only what is thin as a rod.
				if (picture::Thin(one, job.weapon ? 0.5 : 0.25)) {
					const int  side = shot.side * 3 / 2;
					const bool upright = one.high > one.wide;
					auto       slanted = picture::CutOut(picture::Slant(shot.black, shot.side, side, upright, 0), picture::Slant(shot.white, shot.side, side, upright, 255), side);
					if (!slanted.rgba.empty()) {
						slanted.clipped = one.clipped;
						one = std::move(slanted);
					}
				}
				if (!from && !one.rgba.empty()) {
					cut = std::move(one);
					from = shot.from;
				}
			}
			const bool good = from != nullptr;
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
				logger::info("Picture {:08X}: {} ({} menu; pixels drawn: {}), clipped {}", job.id, good ? "made" : "blank", kWayNames[way], seen, cut.clipped);
			}
			if (good) {
				if (!worked) {
					logger::info("Pictures: working, from the {} menu, read from the {} surface", kWayNames[way], from);
				}
				drawnTo = from;
				worked = true;
				failures = 0;
				if (!job.file.empty()) {
					WriteFile(job.file, png);
				}
				continue;
			}
			const auto found = entries.find(job.id);
			if (worked || stopped) {
				if (found != entries.end()) {
					found->second.state = State::kFailed;
				}
				continue;
			}
			// Nothing has ever been drawn, so this says nothing about the item: it gets another go.
			if (found != entries.end()) {
				found->second.state = State::kWanted;
				wanted.push_back(job.id);
			}
			if (++failures >= kTries) {
				failures = 0;
				if (way + 1 < kWays) {
					++way;
					logger::info("Pictures: nothing drawn, so trying from the {} menu", kWayNames[way]);
				} else {
					stopped = true;
					logger::warn("Pictures: the game drew nothing in any way tried, so they are off until it is restarted. Line icons are used.");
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

	// Pictures made by an earlier version in another way are made again.
	constexpr auto kKindFile = "Data/SKSE/Plugins/EmberUI/Pictures/kind.txt";
	constexpr int  kKind = 2;

	void DropOld()
	{
		int kind = 0;
		std::ifstream(kKindFile) >> kind;
		if (kind == kKind) {
			return;
		}
		std::error_code ec;
		std::filesystem::remove_all(kFolder, ec);
		std::filesystem::create_directories(kFolder, ec);
		std::ofstream(kKindFile) << kKind << '\n';
		logger::info("Pictures: made another way in this version, so all are made again");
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

	// Some spells' effects are only a few dots across at the size the game shows them.
	void Enlarge(RE::NiAVObject* a_model)
	{
		RE::NiUpdateData update;
		a_model->Update(update);
		Spot       spot;
		const auto screen = RE::BSGraphics::Renderer::GetScreenSize();
		if (Locate(a_model, spot) && spot.radius > 1.0f) {
			a_model->local.scale *= std::clamp(static_cast<float>(screen.height) * 0.4f / spot.radius, 1.0f, 4.0f);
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
		ID3D11RenderTargetView* frame = nullptr;
	};

	Graphics Card()
	{
		auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
		if (!renderer) {
			return {};
		}
		auto& data = renderer->GetRuntimeData();
		return { reinterpret_cast<ID3D11Device*>(data.forwarder), reinterpret_cast<ID3D11DeviceContext*>(data.context),
			reinterpret_cast<ID3D11RenderTargetView*>(data.renderWindows[0].renderView),
			reinterpret_cast<ID3D11RenderTargetView*>(data.renderTargets[RE::RENDER_TARGETS::kFRAMEBUFFER].RTV) };
	}

	// Somewhere the game may draw the stage. What is bound when a menu draws is not always where the stage
	// ends up, so each likely surface is watched until one is seen to have the drawing on it.
	struct Surface
	{
		const char*             from = "";
		ID3D11RenderTargetView* view = nullptr;    // held for this frame only
		ID3D11Texture2D*        screen = nullptr;  // held for this frame only
		D3D11_TEXTURE2D_DESC    desc{};
		ID3D11Texture2D*        kept = nullptr;  // the whole surface as it was
		ID3D11Texture2D*        black = nullptr;
		ID3D11Texture2D*        white = nullptr;
		D3D11_TEXTURE2D_DESC    made{};
		int                     most = 0;  // the largest square that can be read
		int                     side = 0;  // the square read this time
		bool                    read = false;  // was read this time
	};
	constexpr std::array             kNames{ "bound", "drawn", "window", "frame" };
	std::array<Surface, kNames.size()> surfaces;
	ID3D11RenderTargetView*          after = nullptr;  // what the game left bound after drawing the stage
	bool                             unreadable = false;

	void DropTextures()
	{
		for (auto& surface : surfaces) {
			Free(surface.kept);
			Free(surface.black);
			Free(surface.white);
			surface.made = {};
			surface.read = false;
		}
		Free(after);
	}

	bool MakeTextures(ID3D11Device* a_device, Surface& a_surface)
	{
		const auto& want = a_surface.desc;
		if (a_surface.kept && a_surface.made.Width == want.Width && a_surface.made.Height == want.Height && a_surface.made.Format == want.Format) {
			return true;
		}
		Free(a_surface.kept);
		Free(a_surface.black);
		Free(a_surface.white);
		a_surface.made = {};
		a_surface.most = static_cast<int>(std::min(want.Width, want.Height)) * 9 / 10;
		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = want.Width;
		desc.Height = want.Height;
		desc.MipLevels = desc.ArraySize = 1;
		desc.Format = want.Format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		bool good = SUCCEEDED(a_device->CreateTexture2D(&desc, nullptr, &a_surface.kept));
		desc.Width = desc.Height = static_cast<UINT>(a_surface.most);
		desc.Usage = D3D11_USAGE_STAGING;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		good = good && SUCCEEDED(a_device->CreateTexture2D(&desc, nullptr, &a_surface.black)) && SUCCEEDED(a_device->CreateTexture2D(&desc, nullptr, &a_surface.white));
		if (!good) {
			Free(a_surface.kept);
			Free(a_surface.black);
			Free(a_surface.white);
			return false;
		}
		a_surface.made = want;
		logger::info("Pictures: {} surface is {}x{}, format {}", a_surface.from, want.Width, want.Height, static_cast<int>(want.Format));
		return true;
	}

	// Takes hold of a surface for this frame, unless it can't be read or is one already held.
	void Hold(std::size_t a_which, ID3D11RenderTargetView* a_view, ID3D11Device* a_device)
	{
		auto& surface = surfaces[a_which];
		surface.from = kNames[a_which];
		if (!a_view) {
			return;
		}
		ID3D11Resource*  resource = nullptr;
		ID3D11Texture2D* screen = nullptr;
		a_view->GetResource(&resource);
		if (resource) {
			resource->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&screen));
			resource->Release();
		}
		if (!screen) {
			return;
		}
		D3D11_TEXTURE2D_DESC desc{};
		screen->GetDesc(&desc);
		const bool had = std::ranges::any_of(surfaces, [&](const Surface& a_other) { return a_other.screen == screen; });
		surface.desc = desc;
		if (had || desc.SampleDesc.Count != 1 || OrderOf(desc.Format) == Order::kNone || !MakeTextures(a_device, surface)) {
			Free(screen);
			return;
		}
		surface.screen = screen;
		surface.view = a_view;
		a_view->AddRef();
	}

	// Draws the stage, then puts every surface back as it was, all before anyone sees it. With a model given,
	// it is drawn once over black and once over white, and a square round it is copied out each time.
	bool Draw(RE::Inventory3DManager* a_manager, const Graphics& a_card, RE::NiAVObject* a_model)
	{
		ID3D11RenderTargetView* bound = nullptr;
		a_card.context->OMGetRenderTargets(1, &bound, nullptr);
		Hold(0, bound, a_card.device);
		Hold(1, after, a_card.device);
		Hold(2, a_card.window, a_card.device);
		Hold(3, a_card.frame, a_card.device);
		Free(bound);

		const auto letGo = [&]() {
			for (auto& surface : surfaces) {
				Free(surface.screen);
				Free(surface.view);
			}
		};
		if (std::ranges::none_of(surfaces, [](const Surface& a_one) { return a_one.screen != nullptr; })) {
			if (!unreadable) {
				unreadable = true;
				logger::warn("Pictures: none of the game's surfaces can be read (bound is format {}, {} samples), so line icons are used",
					static_cast<int>(surfaces[0].desc.Format), surfaces[0].desc.SampleDesc.Count);
			}
			return false;
		}

		Spot       spot;
		const auto size = RE::BSGraphics::Renderer::GetScreenSize();
		if (a_model && !Locate(a_model, spot)) {
			letGo();
			return false;
		}
		// The one with the drawing on it can turn up under another name, and then all are read again.
		const char* known = drawnTo;
		if (known && std::ranges::none_of(surfaces, [&](const Surface& a_one) { return a_one.screen && known == a_one.from; })) {
			known = nullptr;
		}
		std::array<D3D11_BOX, kNames.size()> boxes{};
		for (std::size_t i = 0; i < surfaces.size(); ++i) {
			auto& surface = surfaces[i];
			if (!surface.screen) {
				if (a_model) {
					surface.read = false;
				}
				continue;
			}
			a_card.context->CopyResource(surface.kept, surface.screen);
			if (!a_model) {
				continue;
			}
			surface.read = !known || known == surface.from;
			const float scale = static_cast<float>(surface.desc.Height) / static_cast<float>(size.height);
			// Until one has worked, as much as can be read is, in case the model is not where it should be.
			surface.side = worked ? std::clamp(static_cast<int>(spot.radius * 2.16f * scale), 16, surface.most) : surface.most;
			const auto edge = [&](float a_middle, UINT a_room) {
				return static_cast<UINT>(std::clamp(static_cast<int>(a_middle) - surface.side / 2, 0, static_cast<int>(a_room) - surface.side));
			};
			auto& box = boxes[i];
			box.left = edge(spot.x * static_cast<float>(surface.desc.Width) / static_cast<float>(size.width), surface.desc.Width);
			box.top = edge(spot.y * scale, surface.desc.Height);
			box.right = box.left + static_cast<UINT>(surface.side);
			box.bottom = box.top + static_cast<UINT>(surface.side);
			box.back = 1;
		}
		const auto render = [&]() {
			a_manager->Render();
			ID3D11RenderTargetView* left = nullptr;
			a_card.context->OMGetRenderTargets(1, &left, nullptr);
			if (left) {
				Free(after);
				after = left;
			}
		};
		if (a_model) {
			for (const bool light : { false, true }) {
				const float shade = light ? 1.0f : 0.0f;
				const float colour[4]{ shade, shade, shade, 0.0f };
				for (const auto& surface : surfaces) {
					if (surface.screen) {
						a_card.context->ClearRenderTargetView(surface.view, colour);
					}
				}
				render();
				for (std::size_t i = 0; i < surfaces.size(); ++i) {
					if (surfaces[i].screen && surfaces[i].read) {
						a_card.context->CopySubresourceRegion(light ? surfaces[i].white : surfaces[i].black, 0, 0, 0, 0, surfaces[i].screen, 0, &boxes[i]);
					}
				}
			}
		} else {
			render();
		}
		for (const auto& surface : surfaces) {
			if (surface.screen) {
				a_card.context->CopyResource(surface.screen, surface.kept);
			}
		}
		letGo();
		return true;
	}

	bool Fetch(ID3D11DeviceContext* a_context, const Surface& a_surface, ID3D11Texture2D* a_copy, std::vector<std::uint8_t>& a_out, bool a_wait)
	{
		D3D11_MAPPED_SUBRESOURCE map{};
		if (!a_copy || FAILED(a_context->Map(a_copy, 0, D3D11_MAP_READ, a_wait ? 0 : D3D11_MAP_FLAG_DO_NOT_WAIT, &map))) {
			return false;
		}
		const auto order = OrderOf(a_surface.made.Format);
		const auto across = static_cast<std::size_t>(a_surface.side);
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
	bool       effect = false;  // the current one is a spell or shout
	bool       brought = false;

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
				if (effect && !frames) {
					Enlarge(model);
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
				const bool got = std::ranges::all_of(surfaces, [&](const Surface& a_surface) {
					if (!a_surface.read) {
						return true;
					}
					auto& shot = job.shots.emplace_back();
					shot.from = a_surface.from;
					shot.side = a_surface.side;
					return Fetch(card.context, a_surface, a_surface.white, shot.white, wait) && Fetch(card.context, a_surface, a_surface.black, shot.black, wait);
				});
				if (!got || job.shots.empty()) {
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
					job.weapon = found->second.weapon;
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

	// How far along the pictures are, for the bar in our screens. The count starts afresh once all are done.
	std::string Progress()
	{
		static int         made = 0;
		static std::string last;
		int                left = 0, ready = 0;
		bool               off = false;
		{
			std::scoped_lock guard(lock);
			off = stopped || unreadable;
			for (const auto& [id, entry] : entries) {
				if (entry.state == State::kWanted || entry.state == State::kTaken || id == current) {
					++left;
				} else if (entry.state != State::kLooking) {
					++ready;
				}
			}
		}
		static int before = 0;  // how many were finished when this lot began
		if (!left || ready < before) {
			before = ready;
		}
		made = ready - before;
		auto next = off ? std::string(R"("_":"off")") : left ? std::format(R"("_":[{},{}])", made, made + left) : std::string(R"("_":null)");
		return next == last ? std::string{} : (last = std::move(next));
	}

	// Hands each page the pictures it asked for, a few at a time.
	void Deliver()
	{
		if (give[icons::kMenus] && inventory::IsOpen()) {
			if (const auto progress = Progress(); !progress.empty()) {
				give[icons::kMenus]("{" + progress + "}");
			}
		}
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

	void Ask(std::string_view a_menu, RE::UI_MESSAGE_TYPE a_type)
	{
		if (auto* queue = RE::UIMessageQueue::GetSingleton()) {
			queue->AddMessage(RE::BSFixedString(a_menu), a_type, nullptr);
		}
	}

	bool Waiting()
	{
		std::scoped_lock guard(lock);
		return !stopped && !unreadable && (current || !wanted.empty());
	}

	std::atomic_bool easel = false;  // the pausing menu below is up

	// Nothing to see: the game only draws items from within a menu's own drawing step. This one is up only
	// while one of our screens is, and there are pictures to make. Its settings are those of Elerium UI's
	// inventory, which is known to be able to draw them.
	class Easel : public RE::IMenu
	{
	public:
		static constexpr auto NAME = "EmberUIPicturesPaused"sv;

		Easel()
		{
			menuFlags.set(RE::UI_MENU_FLAGS::kPausesGame, RE::UI_MENU_FLAGS::kDisablePauseMenu, RE::UI_MENU_FLAGS::kUsesMenuContext,
				RE::UI_MENU_FLAGS::kCustomRendering);
			depthPriority = 3;
			easel = true;
		}

		~Easel() override { easel = false; }

		static RE::IMenu* Create() { return new Easel(); }

		void PostDisplay() override
		{
			Step();
			// It pauses the game, so it must never outstay the screen it is for.
			if (!inventory::IsOpen() || !Waiting()) {
				Ask(NAME, RE::UI_MESSAGE_TYPE::kHide);
			}
		}
	};

	// Always there. It hands out the pictures, and does the drawing too unless that has to be done above.
	class Studio : public RE::IMenu
	{
	public:
		static constexpr auto NAME = "EmberUIPictures"sv;

		Studio()
		{
			menuFlags.set(RE::UI_MENU_FLAGS::kAlwaysOpen, RE::UI_MENU_FLAGS::kRequiresUpdate, RE::UI_MENU_FLAGS::kAllowSaving,
				RE::UI_MENU_FLAGS::kCustomRendering, RE::UI_MENU_FLAGS::kAdvancesUnderPauseMenu, RE::UI_MENU_FLAGS::kRendersUnderPauseMenu);
			inputContext = Context::kNone;
			depthPriority = 0;
		}

		static RE::IMenu* Create() { return new Studio(); }

		// It goes on while the game is paused, so it moves the character beside the inventory too.
		void AdvanceMovie(float a_interval, std::uint32_t a_time) override
		{
			RE::IMenu::AdvanceMovie(a_interval, a_time);
			character::Tick(false);
			inventory::Tick();
		}

		void PostDisplay() override
		{
			character::Tick(true);
			inventory::Tick();
			if (way == kUnseen || !inventory::IsOpen()) {
				if (!easel) {
					Step();
				}
			} else if (!easel && Waiting()) {
				static std::chrono::steady_clock::time_point asked_;
				if (const auto now = std::chrono::steady_clock::now(); now - asked_ > 500ms) {
					asked_ = now;
					Ask(Easel::NAME, RE::UI_MESSAGE_TYPE::kShow);
				}
			}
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
		DropOld();
		ReadSkipped();
		ui->Register(Studio::NAME, Studio::Create);
		ui->Register(Easel::NAME, Easel::Create);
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
			Ask(Studio::NAME, RE::UI_MESSAGE_TYPE::kShow);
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
		if (!worked) {
			way = kPausing;
		}
		failures = 0;
		logged = 0;
		std::error_code ec;
		std::filesystem::remove_all(kFolder, ec);
		std::filesystem::remove(kSkipFile, ec);
		DropOld();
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
				found->second.weapon = object->Is(RE::FormType::Weapon) || object->Is(RE::FormType::Ammo);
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
