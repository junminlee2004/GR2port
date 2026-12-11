// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <string>
#include <vector>
#include <windows.h>
// windows.h first
#include <commctrl.h>

#include "common/string_util.h"
#include "core/language/language.h"
#include "launcher/art.h"
#include "launcher/key_bindings.h"
#include "launcher/pad_commands.h"
#include "launcher/pad_test.h"
#include "launcher/pad_test_dialog.h"

namespace Gr2Port::Launcher {

namespace {

// Pixels at 96 DPI in the dialog's client area.
constexpr int ClientWidth = 560;
constexpr int ClientHeight = 464;
// The pad list's area takes in its drop-down list.
constexpr RECT PadList{10, 10, 550, 200};
constexpr POINT ViewCorner{10, 42};
constexpr RECT RumbleGroup{10, 352, 276, 404};
constexpr RECT LargeMotorButton{22, 372, 142, 395};
constexpr RECT SmallMotorButton{148, 372, 264, 395};
constexpr RECT SpeakerGroup{284, 352, 550, 404};
constexpr RECT PlayButton{296, 372, 438, 395};
constexpr RECT StatusLine{10, 410, 550, 425};
constexpr RECT HintLine{10, 436, 467, 451};
constexpr RECT OkButton{477, 432, 550, 454};
// How often the pad is read and the view drawn.
constexpr UINT_PTR PollTimer = 1;
constexpr UINT PollMs = 16;

enum Control : int {
    IdPadList = 2201,
    IdRumbleGroup,
    IdLargeMotor,
    IdSmallMotor,
    IdSpeakerGroup,
    IdPlay,
    IdStatus,
    IdHint,
};

struct Tester {
    PadTest::Session session;
    PadTest::Names names;
    std::string guid;
    std::string prompts;
    u32 backend = 0;
    std::string speaker_device;
    // The pads listed, and the one tested: at first the pad with guid, then the one picked.
    std::vector<PadTest::Pad> pads;
    SDL_JoystickID tested = 0;
    UINT dpi = USER_DEFAULT_SCREEN_DPI;
    HFONT font = nullptr;
};

// English text in the language in use, with each {N} replaced by values[N].
std::wstring Tr(std::wstring_view english, const std::vector<std::wstring>& values = {}) {
    return Gr2Port::Language::Text(english, values);
}

int Scaled(const Tester& tester, int value) {
    return MulDiv(value, static_cast<int>(tester.dpi), USER_DEFAULT_SCREEN_DPI);
}

Gdiplus::Color ToGdi(PadTest::Color color) {
    return Gdiplus::Color{255, color.red, color.green, color.blue};
}

class Canvas final : public PadTest::Canvas {
public:
    Canvas(Gdiplus::Graphics& graphics_, const Gdiplus::Font& font_, float scale_)
        : graphics{graphics_}, font{font_}, scale{scale_} {}

    void Box(const PadTest::Area& area, PadTest::Color fill, PadTest::Color edge) override {
        const Gdiplus::SolidBrush brush{ToGdi(fill)};
        const Gdiplus::Pen pen{ToGdi(edge), scale};
        graphics.FillRectangle(&brush, Inside(area));
        graphics.DrawRectangle(&pen, Inside(area));
    }

    void Ellipse(const PadTest::Area& area, PadTest::Color fill, PadTest::Color edge) override {
        const Gdiplus::SolidBrush brush{ToGdi(fill)};
        const Gdiplus::Pen pen{ToGdi(edge), scale};
        graphics.FillEllipse(&brush, Inside(area));
        graphics.DrawEllipse(&pen, Inside(area));
    }

    void Text(const PadTest::Area& area, const std::string& text, PadTest::Color color,
              bool centered) override {
        Gdiplus::StringFormat format;
        format.SetAlignment(centered ? Gdiplus::StringAlignmentCenter
                                     : Gdiplus::StringAlignmentNear);
        format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        format.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        const Gdiplus::SolidBrush brush{ToGdi(color)};
        const std::wstring wide = Common::UTF8ToUTF16W(text);
        const Gdiplus::RectF place{area.left * scale, area.top * scale,
                                   (area.right - area.left) * scale,
                                   (area.bottom - area.top) * scale};
        graphics.DrawString(wide.c_str(), static_cast<INT>(wide.size()), &font, place, &format,
                            &brush);
    }

private:
    // An area's shapes are drawn with their one-pixel edge inside it.
    Gdiplus::RectF Inside(const PadTest::Area& area) const {
        return {(area.left + 0.5f) * scale, (area.top + 0.5f) * scale,
                (area.right - area.left - 1.0f) * scale, (area.bottom - area.top - 1.0f) * scale};
    }

    Gdiplus::Graphics& graphics;
    const Gdiplus::Font& font;
    const float scale;
};

HWND MakeControl(const Tester& tester, HWND parent, const wchar_t* type, const std::wstring& text,
                 DWORD style, int id, const RECT& area) {
    const HWND control = CreateWindowExW(
        0, type, text.c_str(), WS_CHILD | WS_VISIBLE | style, Scaled(tester, area.left),
        Scaled(tester, area.top), Scaled(tester, area.right - area.left),
        Scaled(tester, area.bottom - area.top), parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(tester.font), FALSE);
    return control;
}

// Lists the pads connected now and tests the one shown: the one tested before while it is
// connected, else the pad with wanted, else the first.
// Names the buttons, which on Automatic prompts follow the pad tested.
void NameButtons(HWND window, Tester& tester) {
    const std::string layout = tester.session.NamesLayout(tester.prompts);
    for (size_t i = 0; i < tester.names.size(); ++i) {
        tester.names[i] = Common::UTF16ToUTF8(CombinationText(PadTest::Inputs[i], true, layout));
    }
    SetDlgItemTextW(
        window, IdHint,
        Tr(L"Hold {0} to close.", {CombinationText("options, back", true, layout)}).c_str());
}

void ShowPads(HWND window, Tester& tester, const std::string& wanted) {
    tester.pads = tester.session.Pads();
    const HWND list = GetDlgItem(window, IdPadList);
    SendMessageW(list, CB_RESETCONTENT, 0, 0);
    if (tester.pads.empty()) {
        SendMessageW(list, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(Tr(L"No gamepads detected").c_str()));
    }
    for (size_t i = 0; i < tester.pads.size(); ++i) {
        const std::wstring text =
            Tr(L"{0}: {1}", {std::to_wstring(i + 1), Common::UTF8ToUTF16W(tester.pads[i].name)});
        SendMessageW(list, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }
    auto pad = std::ranges::find(tester.pads, tester.tested, &PadTest::Pad::id);
    if (!wanted.empty() || pad == tester.pads.end()) {
        pad = std::ranges::find(tester.pads, wanted, &PadTest::Pad::guid);
    }
    const int shown = pad != tester.pads.end() ? static_cast<int>(pad - tester.pads.begin()) : 0;
    SendMessageW(list, CB_SETCURSEL, static_cast<WPARAM>(shown), 0);
    EnableWindow(list, !tester.pads.empty());
    const SDL_JoystickID picked = tester.pads.empty() ? 0 : tester.pads[shown].id;
    if (picked != tester.tested) {
        tester.session.Open(picked);
        tester.tested = picked;
    }
    NameButtons(window, tester);
}

// Reads the pad, lists the pads again when one comes or goes, and draws the view again.
void Look(HWND window, Tester& tester) {
    tester.session.Update();
    if (!std::ranges::equal(tester.session.Pads(), tester.pads, {}, &PadTest::Pad::id,
                            &PadTest::Pad::id)) {
        ShowPads(window, tester, {});
    }
    const bool rumble = tester.session.CanRumble();
    EnableWindow(GetDlgItem(window, IdLargeMotor), rumble);
    EnableWindow(GetDlgItem(window, IdSmallMotor), rumble);
    EnableWindow(GetDlgItem(window, IdPlay), tester.session.Connected());
    const RECT view{Scaled(tester, ViewCorner.x), Scaled(tester, ViewCorner.y),
                    Scaled(tester, ViewCorner.x + PadTest::ViewWidth),
                    Scaled(tester, ViewCorner.y + PadTest::ViewHeight)};
    InvalidateRect(window, &view, FALSE);
}

void PaintView(HWND window, Tester& tester) {
    PAINTSTRUCT paint;
    const HDC dc = BeginPaint(window, &paint);
    const float scale = static_cast<float>(tester.dpi) / USER_DEFAULT_SCREEN_DPI;
    const int width = Scaled(tester, PadTest::ViewWidth);
    const int height = Scaled(tester, PadTest::ViewHeight);
    const HBITMAP picture = Art::Render(width, height, [&](Gdiplus::Graphics& graphics) {
        graphics.Clear(Gdiplus::Color{255, 255, 255, 255});
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        const Gdiplus::Font font{
            L"Tahoma", static_cast<Gdiplus::REAL>(MulDiv(8, static_cast<int>(tester.dpi), 72)),
            Gdiplus::FontStyleRegular, Gdiplus::UnitPixel};
        Canvas canvas{graphics, font, scale};
        tester.session.Paint(canvas, tester.names);
    });
    if (picture != nullptr) {
        const HDC source = CreateCompatibleDC(dc);
        const HGDIOBJ kept = SelectObject(source, picture);
        BitBlt(dc, Scaled(tester, ViewCorner.x), Scaled(tester, ViewCorner.y), width, height,
               source, 0, 0, SRCCOPY);
        SelectObject(source, kept);
        DeleteDC(source);
        DeleteObject(picture);
    }
    EndPaint(window, &paint);
}

void Build(HWND window, Tester& tester) {
    SetWindowTextW(window, Tr(L"Test Controller Input").c_str());
    tester.dpi = GetDpiForWindow(window);
    tester.font =
        CreateFontW(-MulDiv(8, static_cast<int>(tester.dpi), 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE,
                    FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                    DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Tahoma");
    RECT frame{0, 0, Scaled(tester, ClientWidth), Scaled(tester, ClientHeight)};
    AdjustWindowRectExForDpi(&frame, static_cast<DWORD>(GetWindowLongW(window, GWL_STYLE)), FALSE,
                             static_cast<DWORD>(GetWindowLongW(window, GWL_EXSTYLE)), tester.dpi);
    const int width = frame.right - frame.left;
    const int height = frame.bottom - frame.top;
    RECT owner{};
    GetWindowRect(GetWindow(window, GW_OWNER), &owner);
    SetWindowPos(window, nullptr, (owner.left + owner.right - width) / 2,
                 (owner.top + owner.bottom - height) / 2, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);

    MakeControl(tester, window, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
                IdPadList, PadList);
    MakeControl(tester, window, WC_BUTTONW, Tr(L"Rumble"), BS_GROUPBOX, IdRumbleGroup, RumbleGroup);
    MakeControl(tester, window, WC_BUTTONW, Tr(L"Large Motor"), BS_PUSHBUTTON | WS_TABSTOP,
                IdLargeMotor, LargeMotorButton);
    MakeControl(tester, window, WC_BUTTONW, Tr(L"Small Motor"), BS_PUSHBUTTON | WS_TABSTOP,
                IdSmallMotor, SmallMotorButton);
    MakeControl(tester, window, WC_BUTTONW, Tr(L"Speaker"), BS_GROUPBOX, IdSpeakerGroup,
                SpeakerGroup);
    MakeControl(tester, window, WC_BUTTONW, Tr(L"Play Test Sound"), BS_PUSHBUTTON | WS_TABSTOP,
                IdPlay, PlayButton);
    MakeControl(tester, window, WC_STATICW, L"", SS_LEFT | SS_NOPREFIX, IdStatus, StatusLine);
    MakeControl(tester, window, WC_STATICW, {}, SS_LEFT | SS_NOPREFIX, IdHint, HintLine);
    MakeControl(tester, window, WC_BUTTONW, Tr(L"OK"), BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK,
                OkButton);
    ShowPads(window, tester, tester.guid);
    Look(window, tester);
    SetTimer(window, PollTimer, PollMs, nullptr);
    SetFocus(GetDlgItem(window, IDOK));
}

INT_PTR CALLBACK TesterProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(window, DWLP_USER, lparam);
        Build(window, *reinterpret_cast<Tester*>(lparam));
        return FALSE;
    }
    auto* const tester = reinterpret_cast<Tester*>(GetWindowLongPtrW(window, DWLP_USER));
    if (tester == nullptr) {
        return FALSE;
    }
    switch (message) {
    case WM_CTLCOLORDLG:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        return reinterpret_cast<INT_PTR>(GetStockObject(WHITE_BRUSH));
    case WM_PAINT:
        PaintView(window, *tester);
        return TRUE;
    case WM_TIMER:
        if (wparam != PollTimer) {
            return FALSE;
        }
        Look(window, *tester);
        if (tester->session.HeldToClose()) {
            EndDialog(window, IDOK);
        }
        return TRUE;
    case WM_COMMAND: {
        const int id = LOWORD(wparam);
        const int code = HIWORD(wparam);
        if (id == IDOK || id == IDCANCEL) {
            KillTimer(window, PollTimer);
            EndDialog(window, id);
        } else if (id == IdLargeMotor && code == BN_CLICKED) {
            tester->session.Rumble(true);
        } else if (id == IdSmallMotor && code == BN_CLICKED) {
            tester->session.Rumble(false);
        } else if (id == IdPlay && code == BN_CLICKED) {
            const std::string played =
                tester->session.Play(tester->backend, tester->speaker_device);
            SetDlgItemTextW(window, IdStatus, Common::UTF8ToUTF16W(played).c_str());
        } else if (id == IdPadList && code == CBN_SELCHANGE) {
            const auto picked =
                static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lparam), CB_GETCURSEL, 0, 0));
            if (picked >= 0 && picked < static_cast<int>(tester->pads.size()) &&
                tester->pads[picked].id != tester->tested) {
                tester->tested = tester->pads[picked].id;
                tester->session.Open(tester->tested);
                NameButtons(window, *tester);
                Look(window, *tester);
            }
        } else {
            return FALSE;
        }
        return TRUE;
    }
    default:
        return FALSE;
    }
}

} // namespace

void TestPad(HWND owner, const std::string& guid, std::string_view prompts, u32 backend,
             const std::string& speaker_device) {
    struct alignas(4) Template {
        DLGTEMPLATE header;
        WORD menu;
        WORD window_class;
        wchar_t title[24];
    };
    Template dialog_template{};
    dialog_template.header.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    wcscpy_s(dialog_template.title, L"Test Controller Input");

    // The pads move no window while the dialog reads them.
    const PadCommands::Pause pause;
    Tester tester;
    tester.guid = guid;
    tester.prompts = prompts;
    tester.backend = backend;
    tester.speaker_device = speaker_device;
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &dialog_template.header, owner, &TesterProc,
                            reinterpret_cast<LPARAM>(&tester));
    DeleteObject(tester.font);
}

} // namespace Gr2Port::Launcher
