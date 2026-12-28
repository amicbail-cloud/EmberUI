#include "Body.h"

#include "Carry.h"
#include "Fit.h"
#include "Rules.h"
#include "Settings.h"

#include <deque>
#include <mutex>

namespace
{
	using Clock = std::chrono::steady_clock;

	constexpr auto kPlugin = "EmberUI.esp";

	constexpr int kPlaces = rules::kSlots + rules::kBottles;  // the slots, then the bottles on the belt

	std::string NameOf(int a_place) { return a_place < rules::kSlots ? rules::SlotName(a_place) : std::format("bottle{}", a_place - rules::kSlots); }

	struct Shown
	{
		RE::FormID  id{};
		const char* node{ "" };
		bool        left{};
		int         out{}, up{}, tilt{}, size{};  // for what has no place of its own on the skeleton
		int         kind{}, place{};

		bool operator==(const Shown& a_other) const { return id == a_other.id && std::string_view(node) == a_other.node && left == a_other.left && out == a_other.out && up == a_other.up && tilt == a_other.tilt && size == a_other.size; }
	};

	enum class Step
	{
		kClear,  // everything of ours
		kDelete,
		kCreate,
		kCount,  // one copy for each place, and none for those in the hands
		kLeft,
		kPlace,
		kTurn,
		kSize,
		kEnable
	};

	struct Call
	{
		Step  step;
		int   slot{};
		Shown shown{};
		fit::Place place{};
	};

	Shown            now[kPlaces]{};  // as IED was last told
	bool             female = false;
	bool             fresh = true;    // it may still have things of ours from the save
	bool             broken = false;  // it did not answer
	int              tries = 0;
	std::deque<Call> calls;  // done one at a time, as each has to follow the one before
	bool             waiting = false;
	Clock::time_point asked{};
	Clock::time_point due{};
	std::atomic_bool  dirty = false;

	std::atomic_uint32_t turn = 0;     // answers to an earlier round are not for us
	std::atomic_int      answer = -1;   // 0 no, 1 yes

	bool HasIED() { return REX::W32::GetModuleHandleW(L"ImmersiveEquipmentDisplays.dll") != nullptr; }

	// Where on the body it goes, by the names IED and the skeleton share. The game hangs a sword on the left hip
	// and an axe or a mace on the right, so those are the other way about.
	Shown Where(const carry::Hung& a_hung)
	{
		using rules::Kind;
		const bool right = a_hung.slot == rules::kHipR || a_hung.slot == rules::kDagR || a_hung.slot == rules::kBack2;
		switch (static_cast<Kind>(a_hung.kind)) {
		case Kind::kSword: return { a_hung.id, right ? "WeaponSwordLeft" : "WeaponSword", right };
		case Kind::kAxe: return { a_hung.id, right ? "WeaponAxe" : "WeaponAxeLeft", !right };
		case Kind::kMace: return { a_hung.id, right ? "WeaponMace" : "WeaponMaceLeft", !right };
		case Kind::kDagger: return { a_hung.id, right ? "WeaponDaggerLeft" : "WeaponDagger", right };
		case Kind::kStaff: return { a_hung.id, right ? "WeaponStaffLeft" : "WeaponStaff", right };
		case Kind::kGreatsword: return { a_hung.id, right ? "WeaponBackLeft" : "WeaponBack", false };
		case Kind::kBattleaxe: return { a_hung.id, right ? "WeaponBackAxeMaceLeft" : "WeaponBack", false };
		case Kind::kBow:
		case Kind::kCrossbow: return { a_hung.id, "WeaponBow", false };
		case Kind::kShield: return { a_hung.id, "ShieldBack", false };
		case Kind::kTorch: return { a_hung.id, "WeaponAxeReverse", false };
		case Kind::kHead: return { a_hung.id, "ExtraPelvisArmorHelmet1", false };
		// Beside where a helmet goes, but worked out from the shape of each.
		case Kind::kBody:
		case Kind::kHands:
		case Kind::kFeet: return { a_hung.id, "NPC Pelvis [Pelv]", false, Settings::Get().beltGap, Settings::Get().beltTop, Settings::Get().beltLean, Settings::Get().beltSize, a_hung.kind, a_hung.slot };
		case Kind::kAmmo: return { a_hung.id, "Quiver", false };
		default: return {};
		}
	}

	// Every point of the model a thing has when it lies about, as it stands to its own middle.
	std::vector<fit::Vec> Points(RE::FormID a_id)
	{
		std::vector<fit::Vec> out;
		const auto*           armor = RE::TESForm::LookupByID<RE::TESObjectARMO>(a_id);
		const auto*           potion = RE::TESForm::LookupByID<RE::AlchemyItem>(a_id);
		const char*           path = armor ? armor->worldModels[female ? 1 : 0].GetModel() : potion ? potion->GetModel() : nullptr;
		if (armor && (!path || !*path)) path = armor->worldModels[female ? 0 : 1].GetModel();
		if (!path || !*path) return out;
		RE::NiPointer<RE::NiNode>             root;
		const RE::BSModelDB::DBTraits::ArgsType how{};
		if (RE::BSModelDB::Demand(path, root, how) != RE::BSResource::ErrorCode::kNone || !root) {
			logger::warn("{:08X} could not be measured, as {} would not load", a_id, path);
			return out;
		}
		RE::BSVisit::TraverseScenegraphGeometries(root.get(), [&](RE::BSGeometry* a_shape) {
			auto*       shape = a_shape->AsTriShape();
			const auto* data = shape && !a_shape->AsDynamicTriShape() ? a_shape->GetGeometryRuntimeData().rendererData : nullptr;
			if (!data || !data->rawVertexData || !data->vertexDesc.HasFlag(RE::BSGraphics::Vertex::VF_VERTEX)) return RE::BSVisit::BSVisitControl::kContinue;
			std::uint64_t layout = 0;
			static_assert(sizeof(layout) == sizeof(data->vertexDesc));
			std::memcpy(&layout, &data->vertexDesc, sizeof(layout));
			const std::size_t step = (layout & 0xF) * 4;
			if (step < 12) return RE::BSVisit::BSVisitControl::kContinue;
			const std::size_t count = shape->GetTrishapeRuntimeData().vertexCount;
			for (std::size_t i = 0; i < count; ++i) {
				RE::NiPoint3 point;
				std::memcpy(&point, data->rawVertexData + i * step, 12);
				for (const RE::NiAVObject* node = a_shape; node && node != root.get(); node = node->parent) {
					point = node->local.translate + node->local.rotate * (point * node->local.scale);
				}
				if (std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z) && point.Length() < 500.0f) out.push_back({ point.x, point.y, point.z });
			}
			return RE::BSVisit::BSVisitControl::kContinue;
		});
		return out;
	}

	// IED will not take what was made during play, such as a potion you brewed, so that is shown as one that looks the same.
	RE::FormID Like(RE::FormID a_id)
	{
		if (a_id < 0xFF000000) return a_id;
		static std::map<std::string, RE::FormID> known;
		const auto* mine = RE::TESForm::LookupByID<RE::AlchemyItem>(a_id);
		const char* path = mine ? mine->GetModel() : nullptr;
		if (!path || !*path) return 0;
		const auto [found, fresh] = known.try_emplace(path, 0);
		if (auto* data = fresh ? RE::TESDataHandler::GetSingleton() : nullptr) {
			for (const auto* other : data->GetFormArray<RE::AlchemyItem>()) {
				if (other && other->GetFormID() < 0xFF000000 && other->GetModel() && _stricmp(other->GetModel(), path) == 0) {
					found->second = other->GetFormID();
					break;
				}
			}
		}
		return found->second;
	}

	fit::Place Hang(const Shown& a_shown)
	{
		using rules::Kind;
		const auto     kind = static_cast<Kind>(a_shown.kind);
		const fit::Vec first{ 0.6231f, -0.7821f, 0.0f };  // over the right hip and to the back of it
		if (a_shown.place >= rules::kSlots) {
			// Bottles stand round the front of the belt, from the middle outwards.
			const int      n = a_shown.place - rules::kSlots;
			const float    round = (9.0f + 18.0f * static_cast<float>(n / 2)) * (n % 2 ? -1.0f : 1.0f) * 3.14159265f / 180.0f;
			const fit::Vec out{ std::sin(round), std::cos(round), 0.0f };
			const auto     shape = Points(a_shown.id);
			const auto     round_ = fit::Round({ 0.0f, 1.0f, 0.0f }, out);
			const float    gap = 8.5f + 4.0f * std::abs(out[0]);
			const float    larger = static_cast<float>(a_shown.size) / 100.0f;
			const float    height = static_cast<float>(a_shown.up);
			if (shape.size() < 8) return { fit::Plus(fit::Times(out, gap + 2.0f), { 0.0f, 0.0f, height - 7.0f }), fit::ToAngles(round_), 0.4f * larger };
			const auto turn = fit::Times(round_, fit::Upright(shape));
			// Ten go side by side from hip to hip, so each has only so much room.
			float wide = 0.0f, tall = 0.0f;
			{
				const auto across = fit::Cross(out, { 0.0f, 0.0f, 1.0f });
				float      a0 = 1e9f, a1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
				for (const auto& point : shape) {
					const auto at = fit::Turn(turn, point);
					a0 = std::min(a0, fit::Dot(at, across));
					a1 = std::max(a1, fit::Dot(at, across));
					z0 = std::min(z0, at[2]);
					z1 = std::max(z1, at[2]);
				}
				wide = std::max(a1 - a0, 0.1f);
				tall = std::max(z1 - z0, 0.1f);
			}
			const float scale = std::min({ 3.8f / wide, 7.5f / tall, 1.0f }) * larger;
			logger::info("Bottle {:08X}: {:.1f} wide and {:.1f} tall, shown at {:.2f}", a_shown.id, wide, tall, scale);
			return fit::Against(shape, turn, out, gap, height, scale);
		}
		const auto away = a_shown.place == rules::kGloves ? fit::Vec{ -0.94f, -0.3412f, 0.0f } :
		                  a_shown.place == rules::kBoots  ? fit::Vec{ -0.6231f, -0.7821f, 0.0f } :
		                  a_shown.place == rules::kChest  ? fit::Vec{ 0.0f, -1.0f, 0.0f } :
		                                                    first;
		// A chest piece over the lower back lies on its side, like a bedroll.
		const float lean = static_cast<float>(a_shown.tilt) + (a_shown.place == rules::kChest ? 90.0f : 0.0f);
		const float top = static_cast<float>(a_shown.up) + (a_shown.place == rules::kChest ? 4.0f : 0.0f);
		const float    size = (kind == Kind::kBody ? 0.7f : kind == Kind::kFeet ? 0.85f : 1.0f) * static_cast<float>(a_shown.size) / 100.0f;
		const auto     points = Points(a_shown.id);
		// How a helmet is turned there. Most armour lies the same way in its own model.
		const fit::Vec angles{ -180.0f, -24.4f, -138.9f };
		const auto     base = fit::Times(fit::Round(first, away), fit::FromAngles(angles));
		if (points.size() < 8) return { fit::Times(away, 25.0f), fit::ToAngles(base), size };
		const auto place = fit::Hang(points, base, away, kind != Kind::kFeet, static_cast<float>(a_shown.out) - (a_shown.place == rules::kChest ? 4.0f : 0.0f), top, lean, size);
		logger::info("{:08X} measured from {} points: at {:.1f} {:.1f} {:.1f}, turned {:.0f} {:.0f} {:.0f}, size {:.2f}", a_shown.id, points.size(), place.position[0],
			place.position[1], place.position[2], place.angles[0], place.angles[1], place.angles[2], place.scale);
		return place;
	}

	class Answer : public RE::BSScript::IStackCallbackFunctor
	{
	public:
		explicit Answer(std::uint32_t a_round) :
			mine(a_round) {}

		void operator()(RE::BSScript::Variable a_result) override
		{
			if (mine == turn) answer = a_result.IsBool() && a_result.GetBool() ? 1 : 0;
		}
		void SetObject(const RE::BSTSmartPointer<RE::BSScript::Object>&) override {}

	private:
		std::uint32_t mine;
	};

	bool Send(RE::PlayerCharacter* a_player, const Call& a_call)
	{
		auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
		if (!vm) return false;
		auto*                      actor = static_cast<RE::Actor*>(a_player);
		const RE::BSFixedString    plugin(kPlugin);
		const RE::BSFixedString    name(NameOf(a_call.slot).c_str());
		const char*                function = "";
		RE::BSScript::IFunctionArguments* args = nullptr;
		const auto make = [](auto... a_args) { return RE::MakeFunctionArguments(std::move(a_args)...); };
		switch (a_call.step) {
		case Step::kClear:
			function = "DeleteAllActor";
			args = make(actor, plugin);
			break;
		case Step::kDelete:
			function = "DeleteItemActor";
			args = make(actor, plugin, name);
			break;
		case Step::kCreate:
			function = "CreateItemActor";
			args = make(actor, plugin, name, bool{ female }, RE::TESForm::LookupByID(a_call.shown.id), a_call.slot < rules::kSlots, RE::BSFixedString(a_call.shown.node));
			break;
		case Step::kCount:
			function = "SetItemEquipmentModeActor";
			args = make(actor, plugin, name, bool{ female }, true, true, false);
			break;
		case Step::kLeft:
			function = "SetItemLeftWeaponActor";
			args = make(actor, plugin, name, bool{ female }, true);
			break;
		case Step::kPlace:
			function = "SetItemPositionActor";
			args = make(actor, plugin, name, bool{ female }, std::vector<float>(a_call.place.position.begin(), a_call.place.position.end()));
			break;
		case Step::kTurn:
			function = "SetItemRotationActor";
			args = make(actor, plugin, name, bool{ female }, std::vector<float>(a_call.place.angles.begin(), a_call.place.angles.end()));
			break;
		case Step::kSize:
			function = "SetItemScaleActor";
			args = make(actor, plugin, name, bool{ female }, float{ a_call.place.scale });
			break;
		case Step::kEnable:
			function = "SetItemEnabledActor";
			args = make(actor, plugin, name, bool{ female }, true);
			break;
		}
		answer = -1;
		RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback(new Answer(turn));
		const bool sent = vm->DispatchStaticCall("IED", function, args, callback);
		return sent;
	}

	void Start(RE::PlayerCharacter* a_player)
	{
		const auto* base = a_player->GetActorBase();
		const bool  woman = base && base->GetSex() == RE::SEX::kFemale;
		if (woman != female) {
			female = woman;
			fresh = true;
		}
		Shown want[kPlaces]{};
		if (Settings::Get().slotsOnBody) {
			for (const auto& hung : carry::Body(a_player)) {
				// Nothing made during play, which IED will not take.
				if (hung.id < 0xFF000000) want[hung.slot] = Where(hung);
			}
			if (Settings::Get().bottles) {
				std::vector<RE::FormID> bottles;
				for (const auto id : carry::Bottles(a_player)) {
					if (const auto like = Like(id)) bottles.push_back(like);
				}
				// Those already there stay where they are, so that drinking one does not move the rest.
				const auto put = [&](int a_place, RE::FormID a_id) { want[a_place] = { a_id, "NPC Pelvis [Pelv]", false, 1, Settings::Get().bottleTop, 0, Settings::Get().bottleSize, static_cast<int>(rules::Kind::kPotion), a_place }; };
				for (int i = rules::kSlots; i < kPlaces; ++i) {
					const auto found = std::ranges::find(bottles, now[i].id);
					if (!now[i].id || found == bottles.end()) continue;
					put(i, now[i].id);
					bottles.erase(found);
				}
				for (int i = rules::kSlots; i < kPlaces && !bottles.empty(); ++i) {
					if (want[i].id) continue;
					put(i, bottles.front());
					bottles.erase(bottles.begin());
				}
			}
		}
		if (fresh) {
			calls.push_back({ Step::kClear });
			std::ranges::fill(now, Shown{});
			fresh = false;
		}
		std::string said;
		for (int i = 0; i < kPlaces; ++i) {
			if (want[i] == now[i]) continue;
			if (now[i].id) calls.push_back({ Step::kDelete, i });
			if (want[i].id) {
				calls.push_back({ Step::kCreate, i, want[i] });
				if (i < rules::kSlots) calls.push_back({ Step::kCount, i });
				if (want[i].left) calls.push_back({ Step::kLeft, i });
				if (want[i].out) {
					const auto place = Hang(want[i]);
					calls.push_back({ Step::kPlace, i, want[i], place });
					calls.push_back({ Step::kTurn, i, want[i], place });
					calls.push_back({ Step::kSize, i, want[i], place });
				}
				calls.push_back({ Step::kEnable, i });
			}
			said += std::format(" {}={:08X}", NameOf(i), want[i].id);
			now[i] = want[i];
		}
		if (!said.empty()) logger::info("On the body:{} ({} steps)", said, calls.size());
	}

	class Events :
		public RE::BSTEventSink<RE::TESContainerChangedEvent>,
		public RE::BSTEventSink<RE::TESEquipEvent>,
		public RE::BSTEventSink<RE::MenuOpenCloseEvent>
	{
	public:
		static Events* Get()
		{
			static Events instance;
			return &instance;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESContainerChangedEvent* a_event, RE::BSTEventSource<RE::TESContainerChangedEvent>*) override
		{
			if (a_event && (a_event->newContainer == 0x14 || a_event->oldContainer == 0x14)) body::Check();
			return RE::BSEventNotifyControl::kContinue;
		}
		RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
		{
			if (a_event && a_event->actor && a_event->actor->IsPlayerRef()) body::Check();
			return RE::BSEventNotifyControl::kContinue;
		}
		RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
		{
			// After changing settings, favourites or the character's sex.
			if (a_event && !a_event->opening) body::Check();
			return RE::BSEventNotifyControl::kContinue;
		}
	};
}

namespace body
{
	void Install()
	{
		if (!HasIED()) return;
		auto* events = Events::Get();
		if (auto* holder = RE::ScriptEventSourceHolder::GetSingleton()) {
			holder->AddEventSink<RE::TESContainerChangedEvent>(events);
			holder->AddEventSink<RE::TESEquipEvent>(events);
		}
		if (auto* ui = RE::UI::GetSingleton()) ui->AddEventSink<RE::MenuOpenCloseEvent>(events);
		logger::info("Immersive Equipment Displays is here, so the slots can be shown on the body");
	}

	void Reset()
	{
		++turn;
		calls.clear();
		waiting = false;
		fresh = true;
		broken = false;
		tries = 0;
		std::ranges::fill(now, Shown{});
		Check();
	}

	void Check() { dirty = true; }

	bool HasIED() { return ::HasIED(); }

	void Tick()
	{
		if (broken || (!dirty && calls.empty()) || !HasIED()) return;
		auto* player = RE::PlayerCharacter::GetSingleton();
		auto* ui = RE::UI::GetSingleton();
		// Scripts stand still in a menu that stops the game.
		if (!player || !player->Is3DLoaded() || !ui || ui->GameIsPaused()) {
			if (waiting) asked = Clock::now();
			due = Clock::now() + 1s;  // and the player's model may be new when it runs on
			return;
		}
		if (calls.empty()) {
			// Let a run of changes settle first.
			if (due == Clock::time_point{}) {
				due = Clock::now() + 250ms;
				return;
			}
			if (Clock::now() < due) return;
			due = {};
			dirty = false;
			Start(player);
			waiting = false;
		}
		while (!calls.empty()) {
			if (waiting) {
				const int got = answer;
				if (got < 0) {
					if (Clock::now() - asked < 10s) return;
					// Start again from nothing, but not for ever.
					logger::warn("Immersive Equipment Displays did not answer");
					++turn;
					calls.clear();
					waiting = false;
					fresh = dirty = true;
					broken = ++tries >= 3;
					return;
				}
				const auto done = calls.front();
				if (!got && done.step != Step::kClear && done.step != Step::kDelete) {
					logger::warn("Immersive Equipment Displays would not take {} {:08X} (step {})", NameOf(done.slot), done.shown.id, static_cast<int>(done.step));
				}
				calls.pop_front();
				waiting = false;
				if (calls.empty()) logger::info("On the body: done");
				continue;
			}
			logger::debug("IED step {} for {}", static_cast<int>(calls.front().step), NameOf(calls.front().slot));
			if (!Send(player, calls.front())) {
				logger::warn("Immersive Equipment Displays' script could not be called");
				calls.clear();
				broken = true;
				return;
			}
			waiting = true;
			asked = Clock::now();
		}
	}
}
