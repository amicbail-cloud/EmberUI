#include "Hud.h"
#include "Body.h"
#include "Carry.h"
#include "Character.h"
#include "Icons.h"
#include "Inventory.h"
#include "Pairs.h"

namespace
{
	void OnMessage(SKSE::MessagingInterface::Message* a_message)
	{
		switch (a_message->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			icons::Install();
			hud::Install();
			inventory::Install(static_cast<PRISMA_UI_API::IVPrismaUI1*>(PRISMA_UI_API::RequestPluginAPI(PRISMA_UI_API::InterfaceVersion::V1)));
			carry::Install();
			body::Install();
			character::Install();
			break;
		case SKSE::MessagingInterface::kSaveGame:
			carry::Saving();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			carry::Suspend();
			character::End();
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			icons::Reset();
			hud::Reset();
			inventory::Reset();
			carry::Reset();
			body::Reset();
			break;
		default:
			break;
		}
	}
}

extern "C" DLLEXPORT bool SKSEPlugin_Load(const SKSE::LoadInterface* a_skse)
{
	REL::Module::reset();
	SKSE::Init(a_skse);
	pairs::Register();
	return SKSE::GetMessagingInterface()->RegisterListener("SKSE", OnMessage);
}
