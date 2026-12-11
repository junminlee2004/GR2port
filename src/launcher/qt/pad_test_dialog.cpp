// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <vector>
#include <QComboBox>
#include <QDialog>
#include <QGroupBox>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QWidget>

#include "launcher/pad_commands.h"
#include "launcher/pad_test.h"
#include "launcher/qt/key_bindings.h"
#include "launcher/qt/pad_test_dialog.h"
#include "launcher/qt/text.h"

namespace Gr2Port::Launcher {

namespace {

// The dialog's client area and the places of its controls, in pixels at 96 DPI, as the Windows
// launcher's dialog has them.
constexpr int ClientWidth = 560;
constexpr int ClientHeight = 464;
constexpr QRect PadList{QPoint{10, 10}, QPoint{549, 31}};
constexpr QPoint ViewCorner{10, 42};
constexpr QRect RumbleGroup{QPoint{10, 352}, QPoint{275, 403}};
constexpr QRect LargeMotorButton{QPoint{22, 372}, QPoint{141, 394}};
constexpr QRect SmallMotorButton{QPoint{148, 372}, QPoint{263, 394}};
constexpr QRect SpeakerGroup{QPoint{284, 352}, QPoint{549, 403}};
constexpr QRect PlayButton{QPoint{296, 372}, QPoint{437, 394}};
constexpr QRect StatusLine{QPoint{10, 410}, QPoint{549, 424}};
constexpr QRect HintLine{QPoint{10, 436}, QPoint{466, 450}};
constexpr QRect OkButton{QPoint{477, 432}, QPoint{549, 453}};
// How often the pad is read and the view drawn.
constexpr int PollMs = 16;

QColor ToQt(PadTest::Color color) {
    return QColor{color.red, color.green, color.blue};
}

// An area's shapes are drawn with their one-pixel edge inside it.
QRectF Inside(const PadTest::Area& area) {
    return QRectF{area.left + 0.5, area.top + 0.5, area.right - area.left - 1.0,
                  area.bottom - area.top - 1.0};
}

class Canvas final : public PadTest::Canvas {
public:
    explicit Canvas(QPainter& painter_) : painter{painter_} {}

    void Box(const PadTest::Area& area, PadTest::Color fill, PadTest::Color edge) override {
        painter.setPen(ToQt(edge));
        painter.setBrush(ToQt(fill));
        painter.drawRect(Inside(area));
    }

    void Ellipse(const PadTest::Area& area, PadTest::Color fill, PadTest::Color edge) override {
        painter.setPen(ToQt(edge));
        painter.setBrush(ToQt(fill));
        painter.drawEllipse(Inside(area));
    }

    void Text(const PadTest::Area& area, const std::string& text, PadTest::Color color,
              bool centered) override {
        painter.setPen(ToQt(color));
        painter.drawText(
            QRect{QPoint{area.left, area.top}, QPoint{area.right - 1, area.bottom - 1}},
            (centered ? Qt::AlignHCenter : Qt::AlignLeft) | Qt::AlignVCenter,
            QString::fromStdString(text));
    }

private:
    QPainter& painter;
};

// The pad as the session last read it.
class View final : public QWidget {
public:
    View(QWidget* parent, const PadTest::Session& session_, const PadTest::Names& names_)
        : QWidget{parent}, session{session_}, names{names_} {}

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter{this};
        painter.setRenderHint(QPainter::Antialiasing);
        Canvas canvas{painter};
        session.Paint(canvas, names);
    }

private:
    const PadTest::Session& session;
    const PadTest::Names& names;
};

} // namespace

void TestPad(QWidget* owner, const std::string& guid, std::string_view prompts, u32 backend,
             const std::string& speaker_device) {
    // The pads move no window while the dialog reads them.
    const PadCommands::Pause pause;
    PadTest::Session session;
    PadTest::Names names;

    QDialog dialog{owner};
    dialog.setWindowTitle(Tr("Test Controller Input"));
    dialog.setFixedSize(ClientWidth, ClientHeight);
    dialog.setFont(DialogFont());

    auto* const list = new QComboBox{&dialog};
    list->setGeometry(PadList);
    auto* const view = new View{&dialog, session, names};
    view->setGeometry(QRect{ViewCorner, QSize{PadTest::ViewWidth, PadTest::ViewHeight}});
    (new QGroupBox{Tr("Rumble"), &dialog})->setGeometry(RumbleGroup);
    auto* const large = new QPushButton{Tr("Large Motor"), &dialog};
    large->setGeometry(LargeMotorButton);
    large->setAutoDefault(false);
    auto* const small = new QPushButton{Tr("Small Motor"), &dialog};
    small->setGeometry(SmallMotorButton);
    small->setAutoDefault(false);
    (new QGroupBox{Tr("Speaker"), &dialog})->setGeometry(SpeakerGroup);
    auto* const play = new QPushButton{Tr("Play Test Sound"), &dialog};
    play->setGeometry(PlayButton);
    play->setAutoDefault(false);
    auto* const status = new QLabel{&dialog};
    status->setGeometry(StatusLine);
    status->setTextFormat(Qt::PlainText);
    auto* const hint = new QLabel{&dialog};
    hint->setGeometry(HintLine);
    auto* const ok = new QPushButton{Tr("OK"), &dialog};
    ok->setGeometry(OkButton);
    ok->setDefault(true);

    // The buttons' names, which on Automatic prompts follow the pad tested.
    const auto name_buttons = [&] {
        const std::string layout = session.NamesLayout(prompts);
        for (size_t i = 0; i < names.size(); ++i) {
            names[i] = CombinationText(PadTest::Inputs[i], true, layout).toStdString();
        }
        hint->setText(Tr("Hold {0} to close.",
                         {CombinationText("options, back", true, layout).toStdString()}));
    };

    // The pads listed, and the one tested: at first the pad with guid, then the one picked.
    std::vector<PadTest::Pad> pads;
    SDL_JoystickID tested = 0;
    const auto show_pads = [&](const std::string& wanted) {
        pads = session.Pads();
        list->clear();
        if (pads.empty()) {
            list->addItem(Tr("No gamepads detected"));
        }
        for (size_t i = 0; i < pads.size(); ++i) {
            list->addItem(Tr("{0}: {1}", {std::to_string(i + 1), pads[i].name}));
        }
        auto pad = std::ranges::find(pads, tested, &PadTest::Pad::id);
        if (!wanted.empty() || pad == pads.end()) {
            pad = std::ranges::find(pads, wanted, &PadTest::Pad::guid);
        }
        const int shown = pad != pads.end() ? static_cast<int>(pad - pads.begin()) : 0;
        list->setCurrentIndex(shown);
        list->setEnabled(!pads.empty());
        const SDL_JoystickID picked = pads.empty() ? 0 : pads[shown].id;
        if (picked != tested) {
            session.Open(picked);
            tested = picked;
        }
        name_buttons();
    };
    const auto look = [&] {
        session.Update();
        if (!std::ranges::equal(session.Pads(), pads, {}, &PadTest::Pad::id, &PadTest::Pad::id)) {
            show_pads({});
        }
        large->setEnabled(session.CanRumble());
        small->setEnabled(session.CanRumble());
        play->setEnabled(session.Connected());
        view->update();
    };
    show_pads(guid);
    look();

    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &dialog, [&] {
        look();
        if (session.HeldToClose()) {
            dialog.accept();
        }
    });
    QObject::connect(list, &QComboBox::activated, &dialog, [&](int picked) {
        if (picked >= 0 && picked < static_cast<int>(pads.size()) && pads[picked].id != tested) {
            tested = pads[picked].id;
            session.Open(tested);
            name_buttons();
            look();
        }
    });
    QObject::connect(large, &QPushButton::clicked, &dialog, [&] { session.Rumble(true); });
    QObject::connect(small, &QPushButton::clicked, &dialog, [&] { session.Rumble(false); });
    QObject::connect(play, &QPushButton::clicked, &dialog, [&] {
        status->setText(QString::fromStdString(session.Play(backend, speaker_device)));
    });
    QObject::connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
    timer.start(PollMs);
    dialog.exec();
}

} // namespace Gr2Port::Launcher
