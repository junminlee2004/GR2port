// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#ifdef _WIN32
#include <windows.h>
#endif

// Where the Windows and the Qt Setup dialog place the controls they lay out alike: pixels at 96 DPI
// in the dialog's client area, measured from Rise of the Tomb Raider's Setup dialog. For the two
// setup_dialog.cpp files only.
namespace Gr2Port::Launcher {

#ifdef _WIN32
using Area = RECT;
#else
// A rectangle by its edges; the right and bottom edges lie outside it.
struct Area {
    int left;
    int top;
    int right;
    int bottom;
};
#endif

constexpr int ClientWidth = 602;
constexpr int BannerHeight = 50;
constexpr int CheckLeft = 198;
constexpr int CheckWidth = 220;
constexpr int CheckHeight = 17;
constexpr int FullscreenTop = 88;
constexpr int ExclusiveTop = 111;
constexpr int LabelLeft = 18;
constexpr int LabelWidth = 170;
constexpr int ComboLeft = 198;
constexpr int ComboWidth = 225;
constexpr int ComboHeight = 22;
// The buttons below the pages; the Qt dialog's Place drops them by its PageDrop.
constexpr Area DefaultsButton{10, 437, 143, 459};
constexpr Area OkButton{433, 437, 506, 459};
constexpr Area CancelButton{514, 437, 587, 459};

// The Cheats & Extras tab: the screenshots' section above the list of extras.
constexpr Area ScreenshotGroup{18, 88, 577, 136};
constexpr int ScreenshotPopupTop = 109;
constexpr Area ExtrasList{18, 144, 577, 424};
constexpr int OnlineIdTop = 121;
constexpr int PasswordTop = 150;
constexpr int AvatarTop = 192;
constexpr Area AvatarChooseButton{338, 252, 448, 274};
// More Settings opens the proxy's group below it; the page then scrolls down to OnlineMoreBottom.
constexpr Area MoreSettingsButton{18, 356, 218, 379};
constexpr Area ProxyGroup{18, 388, 577, 565};
constexpr int ProxyHostTop = 410;
constexpr int ProxyPortTop = 439;
constexpr int ProxyUsernameTop = 468;
constexpr int ProxyPasswordTop = 497;
constexpr int ProxyPortWidth = 70;
constexpr int ProxyNoteTop = 527;
constexpr int ProxyNoteHeight = 32;
constexpr int OnlineMoreBottom = 573;

// The Paths tab.
constexpr Area GameFolderGroup{18, 88, 577, 146};
constexpr int GameFolderTop = 111;
constexpr Area BrowseButton{477, 110, 565, 133};
constexpr Area UserFolderGroup{18, 156, 577, 258};
constexpr int PortableTop = 177;
constexpr int GlobalTop = 219;
constexpr int FolderPathInset = 18;
constexpr int FolderPathDrop = 18;
constexpr int PathsNoteTop = 262;
constexpr Area ImportSaveButton{18, 281, 288, 304};
// Verify Game Files: its button with a note beside it, then a line for each archive.
constexpr Area VerifyGroup{18, 310, 577, 424};
constexpr Area VerifyButton{30, 329, 210, 352};
constexpr int VerifyNoteLeft = 218;
constexpr int VerifyNoteTop = 327;
constexpr int VerifyRowTop = 360;

// The Controller tab: GR2Launcher's controller settings in two columns of group boxes.
constexpr Area ControllerGroup{18, 88, 290, 280};
constexpr Area ActivePadGroup{300, 88, 577, 154};
constexpr Area DefaultPadGroup{300, 160, 577, 280};
constexpr Area SetDefaultPadButton{312, 220, 565, 243};
constexpr Area RemoveDefaultPadButton{312, 249, 565, 272};
constexpr int GroupInset = 12;
constexpr int ToggleTop = 108;
constexpr int ToggleStep = 18;
constexpr int GyroDeadzoneTop = 234;
constexpr int PadTop = 108;
constexpr int PadIdTop = 134;
constexpr int DefaultPadNameTop = 180;
constexpr int DefaultPadIdTop = 198;
constexpr int InfoHeight = 15;
constexpr int SliderTop = 16;
constexpr int SliderHeight = 26;
constexpr int SliderOverhang = 6;
constexpr int SliderValueWidth = 36;
// The value of an HDR slider: Automatic, or nits.
constexpr int NitValueWidth = 110;

// The Controller tab's sensitivity sliders: their group box, the check box under them, the places
// each shows and the setting's steps per place.
constexpr Area SensitivityGroup{18, 518, 577, 726};
constexpr int SlideMotionTop = 702;
constexpr int SensitivityPlaces = 100;
constexpr int SensitivityStep = 2;

// The Mouse && Keyboard tab: the speeds are in percent of the base speed. The page scrolls down
// to MousePageBottom.
constexpr int SpeedLow = 10;
constexpr int SpeedHigh = 300;
constexpr int MouseDpiTop = 226;
constexpr int PromptsTop = 274;
// The Controller tab shows the same setting. That page scrolls down to ControllerPageBottom.
constexpr int PadPromptsTop = 734;
constexpr int MouseNoteTop = 328;
constexpr int TouchSwipeTop = 384;
constexpr int TouchSwipeNoteTop = 404;
constexpr Area KeyBindingsButton{18, 444, 178, 467};
constexpr Area PadBindingsButton{433, 734, 577, 756};
constexpr Area PadTestButton{433, 762, 577, 784};
constexpr int ControllerPageBottom = 792;
constexpr int MousePageBottom = 475;
constexpr int TrophyPopupsTop = 118;
constexpr Area TrophyViewerButton{18, 146, 178, 169};
// The inputs that open the trophy list in the game: a heading, the keys' row, the pad buttons' row.
constexpr int TrophyListTop = 192;
constexpr int TrophyKeysTop = 214;
constexpr int TrophyButtonsTop = 244;
constexpr int TrophyInputsWidth = 150;
constexpr int TrophyChangeLeft = 356;
constexpr int TrophyChangeWidth = 110;
constexpr int TrophyClearLeft = 472;
constexpr int TrophyClearWidth = 90;

// Labels fit their longest translation.
constexpr int ChoiceLabelWidth = 170;
constexpr int ChoiceLeft = 194;
constexpr int ChoiceWidth = 150;

} // namespace Gr2Port::Launcher
