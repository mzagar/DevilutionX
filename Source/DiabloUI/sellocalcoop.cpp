/**
 * @file sellocalcoop.cpp
 *
 * Local co-op lobby: select seat count and a hero per seat, then start.
 */
#include "DiabloUI/sellocalcoop.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "DiabloUI/diabloui.h"
#include "DiabloUI/hero/selhero.h"
#include "DiabloUI/selok.h"
#include "DiabloUI/selyesno.h"
#include "DiabloUI/ui_flags.hpp"
#include "DiabloUI/ui_item.h"
#include "control/control.hpp"
#include "engine/assets.hpp"
#include "engine/point.hpp"
#include "multi.h"
#include "controls/controller.h"
#include "options.h"
#include "pfile.h"
#include "player.h"
#include "pfile.h"
#include "utils/language.h"
#include "utils/str_cat.hpp"
#include "utils/log.hpp"
#include "utils/sdl_geometry.h"
#include "utils/ui_fwd.h"

namespace devilution {

namespace {

bool selcoop_endMenu = false;
int selcoop_seats = 2;
uint32_t selcoop_saveNumbers[4] = {};

std::vector<std::unique_ptr<UiItemBase>> vecSelCoopDialog;
std::vector<std::unique_ptr<UiListItem>> vecSelCoopItems;

enum class ModeChoice : int {
	LocalCoop = 0,
	Online = 1,
};

MultiPlayerMode selcoop_modeResult;

void SelcoopModeSelect(size_t value)
{
	selcoop_modeResult = vecSelCoopItems[value]->m_value == static_cast<int>(ModeChoice::LocalCoop)
	    ? MultiPlayerMode::LocalCoop
	    : MultiPlayerMode::Online;
	selcoop_endMenu = true;
}

void SelcoopModeEsc()
{
	selcoop_modeResult = MultiPlayerMode::Cancelled;
	selcoop_endMenu = true;
}

void SelcoopFree()
{
	ArtBackground = std::nullopt;
	vecSelCoopDialog.clear();
	vecSelCoopItems.clear();
}

void SelcoopSelect(size_t value)
{
	if (value < vecSelCoopItems.size()) {
		selcoop_seats = vecSelCoopItems[value]->m_value;
	}
	selcoop_endMenu = true;
}

void SelcoopEsc()
{
	selcoop_seats = 0; // signals cancel
	selcoop_endMenu = true;
}

bool SelcoopSelectSeats()
{
	Log("LocalCoop: seat-count dialog opened");
	selcoop_endMenu = false;

	LoadBackgroundArt("ui_art\\selgame");
	UiAddBackground(&vecSelCoopDialog);
	UiAddLogo(&vecSelCoopDialog);

	const Point uiPosition = GetUIRectangle().position;

	SDL_Rect rect = MakeSdlRect(uiPosition.x + 24, uiPosition.y + 161, 590, 35);
	vecSelCoopDialog.push_back(std::make_unique<UiArtText>(
	    _("Local Co-op: Number of Players").data(), rect,
	    UiFlags::AlignCenter | UiFlags::FontSize30 | UiFlags::ColorUiSilver, 3));

	vecSelCoopItems.clear();
	vecSelCoopItems.push_back(std::make_unique<UiListItem>(_("2 Players"), 2));
	vecSelCoopItems.push_back(std::make_unique<UiListItem>(_("3 Players"), 3));
	vecSelCoopItems.push_back(std::make_unique<UiListItem>(_("4 Players"), 4));

	rect = MakeSdlRect(uiPosition.x + 265, uiPosition.y + 256, 320, 26);
	vecSelCoopDialog.push_back(std::make_unique<UiList>(
	    vecSelCoopItems, 3, uiPosition.x + 265, uiPosition.y + 256,
	    320, 26, UiFlags::AlignCenter | UiFlags::FontSize24 | UiFlags::ColorUiGold));

	SDL_Rect rectOk = MakeSdlRect(uiPosition.x + 239, uiPosition.y + 390, 120, 35);
	vecSelCoopDialog.push_back(std::make_unique<UiArtTextButton>(
	    _("OK"), &UiFocusNavigationSelect, rectOk,
	    UiFlags::AlignCenter | UiFlags::FontSize30 | UiFlags::ColorUiGold));

	SDL_Rect rectCancel = MakeSdlRect(uiPosition.x + 489, uiPosition.y + 390, 144, 35);
	vecSelCoopDialog.push_back(std::make_unique<UiArtTextButton>(
	    _("Cancel"), &UiFocusNavigationEsc, rectCancel,
	    UiFlags::AlignCenter | UiFlags::FontSize30 | UiFlags::ColorUiGold));

	UiInitList(nullptr, SelcoopSelect, SelcoopEsc, vecSelCoopDialog, true);

	// UiPollAndRender() dispatches pointer events to the active list itself;
	// UiItemMouseEvents() must not be called with a null event.
	while (!selcoop_endMenu) {
		UiClearScreen();
		UiPollAndRender();
	}

	SelcoopFree();
	Log("LocalCoop: seat-count dialog closed -> seats={}", selcoop_seats);
	return selcoop_seats >= 2;
}

} // namespace


namespace {

char claim_Lines[4][80];
bool claim_Ready[4];
bool claim_PrevA[4];
bool claim_End;
bool claim_Cancelled;

void ClaimEsc()
{
	claim_Cancelled = true;
	claim_End = true;
}

void ClaimFree()
{
	ArtBackground = std::nullopt;
	vecSelCoopDialog.clear();
}

void ClaimRefresh(int seats)
{
	for (int seat = 0; seat < 4; seat++) {
		if (seat >= seats) {
			claim_Lines[seat][0] = '\0';
			continue;
		}
		const std::string padName = SeatDeviceName(static_cast<uint8_t>(seat));
		if (padName.empty()) {
			std::snprintf(claim_Lines[seat], sizeof(claim_Lines[seat]),
			    _("Player %d: no controller connected").data(), seat + 1);
		} else if (claim_Ready[seat]) {
			std::snprintf(claim_Lines[seat], sizeof(claim_Lines[seat]),
			    _("Player %d: %s - ready").data(), seat + 1, padName.c_str());
		} else {
			std::snprintf(claim_Lines[seat], sizeof(claim_Lines[seat]),
			    _("Player %d: %s - press A").data(), seat + 1, padName.c_str());
		}
	}
}

/// Asks each player to press A on their own controller, then reports success.
bool SelcoopClaimControllers(int seats)
{
	claim_End = false;
	claim_Cancelled = false;
	for (int seat = 0; seat < 4; seat++) {
		claim_Ready[seat] = false;
		claim_PrevA[seat] = true; // ignore buttons held over from the previous dialog
	}

	LoadBackgroundArt("ui_art\\selgame");
	UiAddBackground(&vecSelCoopDialog);
	UiAddLogo(&vecSelCoopDialog);

	const Point uiPosition = GetUIRectangle().position;
	SDL_Rect rect = MakeSdlRect(uiPosition.x + 24, uiPosition.y + 120, 590, 35);
	vecSelCoopDialog.push_back(std::make_unique<UiArtText>(
	    _("Local Co-op: Controllers").data(), rect,
	    UiFlags::AlignCenter | UiFlags::FontSize30 | UiFlags::ColorUiSilver, 3));

	rect = MakeSdlRect(uiPosition.x + 24, uiPosition.y + 160, 590, 21);
	vecSelCoopDialog.push_back(std::make_unique<UiArtText>(
	    _("Each player presses A on their own controller.").data(), rect,
	    UiFlags::AlignCenter | UiFlags::FontSize12 | UiFlags::ColorUiSilverDark));

	for (int seat = 0; seat < seats; seat++) {
		rect = MakeSdlRect(uiPosition.x + 24, uiPosition.y + 200 + seat * 30, 590, 26);
		vecSelCoopDialog.push_back(std::make_unique<UiArtText>(
		    claim_Lines[seat], rect, UiFlags::AlignCenter | UiFlags::FontSize24 | UiFlags::ColorUiGold));
	}

	rect = MakeSdlRect(uiPosition.x + 489, uiPosition.y + 429, 144, 35);
	vecSelCoopDialog.push_back(std::make_unique<UiArtTextButton>(
	    _("Cancel"), &ClaimEsc, rect,
	    UiFlags::AlignCenter | UiFlags::FontSize30 | UiFlags::ColorUiGold));

	UiInitList(nullptr, nullptr, ClaimEsc, vecSelCoopDialog, true);

	while (!claim_End) {
		for (int seat = 0; seat < seats; seat++) {
			if (SeatDeviceName(static_cast<uint8_t>(seat)).empty()) {
				claim_Ready[seat] = false;
				continue;
			}
			const bool nowA = IsControllerButtonPressedOnSeat(static_cast<uint8_t>(seat), ControllerButton_BUTTON_A);
			if (nowA && !claim_PrevA[seat])
				claim_Ready[seat] = true;
			claim_PrevA[seat] = nowA;
		}
		bool allReady = true;
		for (int seat = 0; seat < seats; seat++) {
			if (!claim_Ready[seat])
				allReady = false;
		}
		ClaimRefresh(seats);
		UiClearScreen();
		UiPollAndRender();
		if (allReady)
			claim_End = true;
	}

	const bool ok = !claim_Cancelled;
	ClaimFree();
	return ok;
}

} // namespace

MultiPlayerMode UiMultiPlayerModeDialog()
{
	Log("LocalCoop: mode dialog opened");
	selcoop_modeResult = MultiPlayerMode::Cancelled;
	selcoop_endMenu = false;

	selcoop_seats = 2;
	LoadBackgroundArt("ui_art\\selconn");
	UiAddBackground(&vecSelCoopDialog);
	UiAddLogo(&vecSelCoopDialog);

	const Point uiPosition = GetUIRectangle().position;

	SDL_Rect rect = MakeSdlRect(uiPosition.x + 24, uiPosition.y + 161, 590, 35);
	vecSelCoopDialog.push_back(std::make_unique<UiArtText>(
	    _("Multi Player").data(), rect,
	    UiFlags::AlignCenter | UiFlags::FontSize30 | UiFlags::ColorUiSilver, 3));

	vecSelCoopItems.clear();
	vecSelCoopItems.push_back(std::make_unique<UiListItem>(_("Local Co-op"), static_cast<int>(ModeChoice::LocalCoop)));
	vecSelCoopItems.push_back(std::make_unique<UiListItem>(_("Online Multiplayer"), static_cast<int>(ModeChoice::Online)));

	vecSelCoopDialog.push_back(std::make_unique<UiList>(
	    vecSelCoopItems, 2, uiPosition.x + 265, uiPosition.y + 256,
	    320, 30, UiFlags::AlignCenter | UiFlags::FontSize24 | UiFlags::ColorUiGold));

	const SDL_Rect rectOk = MakeSdlRect(uiPosition.x + 239, uiPosition.y + 429, 120, 35);
	vecSelCoopDialog.push_back(std::make_unique<UiArtTextButton>(
	    _("OK"), &UiFocusNavigationSelect, rectOk,
	    UiFlags::AlignCenter | UiFlags::FontSize30 | UiFlags::ColorUiGold));

	const SDL_Rect rectCancel = MakeSdlRect(uiPosition.x + 489, uiPosition.y + 429, 144, 35);
	vecSelCoopDialog.push_back(std::make_unique<UiArtTextButton>(
	    _("Cancel"), &UiFocusNavigationEsc, rectCancel,
	    UiFlags::AlignCenter | UiFlags::FontSize30 | UiFlags::ColorUiGold));

	UiInitList(nullptr, SelcoopModeSelect, SelcoopModeEsc, vecSelCoopDialog, true);

	while (!selcoop_endMenu) {
		UiClearScreen();
		UiPollAndRender();
	}

	SelcoopFree();
	Log("LocalCoop: mode dialog closed -> {}", static_cast<int>(selcoop_modeResult));
	return selcoop_modeResult;
}

bool UiLocalCoopLobbyDialog()
{
	// Step 0: check for a saved co-op session to resume
	if (pfile_load_coop_session_descriptor()) {
		bool resumable = true;
		for (uint8_t seat = 0; seat < gbLocalCoopSeats; ++seat) {
			const uint32_t saveNum = gbLocalCoopSaveSlot[seat];
			if (!pfile_save_exists(saveNum))
				resumable = false;
		}
		if (!resumable) {
			UiSelOkDialog(_("Local Co-op").data(),
			    _("A saved co-op session was found, but a hero archive is missing. Starting a new session.").data(), false);
			pfile_clear_coop_session_descriptor();
		} else {
			const bool resume = UiSelHeroYesNoDialog(
			    _("Resume Co-op Game?").data(),
			    _("A saved local co-op session was found. Resume it?").data());
			if (resume) {
				// The descriptor has restored gbLocalCoopSeats and gbLocalCoopSaveSlot
				gbLocalCoopLobbySeats = gbLocalCoopSeats;
				LoadLocalCoopSettings();
				gbLocalCoopResume = true;
				return true;
			}
			// User chose to start fresh; clear the old descriptor
			pfile_clear_coop_session_descriptor();
		}
	}

	// Step 1: pick seat count
	if (!SelcoopSelectSeats())
		return false; // cancelled

	const int seats = selcoop_seats;

	// The hero dialogs build and validate a hero in Players[0]; make sure the
	// slots exist before any session has allocated them.
	if (Players.size() < MAX_PLRS)
		Players.resize(MAX_PLRS);

	// Step 2: every player claims their own controller, so it is visible who is who.
	if (!SelcoopClaimControllers(seats))
		return false;

	// Step 3: pick a hero for each seat. Two seats must never load the same
	// archive; that would give two players one hero.
	for (int seat = 0; seat < seats; ++seat) {
		while (true) {
			_selhero_selections heroResult = SELHERO_NEW_DUNGEON;
			uint32_t saveNumber = 0;

			Log("LocalCoop: hero picker for seat {}", seat);
			{
				const std::string prompt = StrCat(
				    _("Player "), seat + 1, _(": choose your hero with your controller."));
				UiSelOkDialog(_("Local Co-op").data(), prompt.c_str(), false);
			}
			UiSelHeroMultDialog(
			    pfile_ui_set_hero_infos,  // fninfo
			    pfile_ui_save_create,     // fncreate
			    pfile_delete_save,        // fnremove
			    pfile_ui_set_class_stats, // fnstats
			    &heroResult, &saveNumber);

			Log("LocalCoop: hero picker for seat {} returned result={} save={}", seat,
			    static_cast<int>(heroResult), saveNumber);
			if (heroResult == SELHERO_PREVIOUS) {
				// User backed out of hero selection
				return false;
			}

			bool duplicate = false;
			for (int other = 0; other < seat; ++other) {
				if (selcoop_saveNumbers[other] == saveNumber)
					duplicate = true;
			}
			if (duplicate) {
				UiSelOkDialog(_("Local Co-op").data(),
				    _("That hero is already playing in this session. Choose a different hero.").data(), false);
				continue;
			}

			Log("LocalCoop: seat {} -> save {}", seat, saveNumber);
			selcoop_saveNumbers[seat] = saveNumber;
			break;
		}
	}

	// Step 3: configure the session. This is a one-shot override: the Settings
	// option is left alone so a later Single Player start is single player.
	gbLocalCoopLobbySeats = static_cast<uint8_t>(seats);
	LoadLocalCoopSettings();
	Log("LocalCoop: starting session with {} seats, slots {},{},{},{}", seats,
	    gbLocalCoopSaveSlot[0], gbLocalCoopSaveSlot[1], gbLocalCoopSaveSlot[2], gbLocalCoopSaveSlot[3]);
	gbLocalCoopSeats = static_cast<uint8_t>(seats);

	// Store the per-seat save slots so InitLocalCoop loads the right heroes.
	// Slot 0 is legal, so mark the array as filled instead of testing for 0.
	for (int seat = 0; seat < seats; ++seat) {
		gbLocalCoopSaveSlot[seat] = selcoop_saveNumbers[seat];
	}
	gbLocalCoopSaveSlotsSet = true;

	// Clear any stale session descriptor (fresh session)
	pfile_clear_coop_session_descriptor();

	return true;
}

} // namespace devilution