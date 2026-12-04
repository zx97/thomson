// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "GameItem.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QStringList>
#include <QTextStream>
#include <QTouchEvent>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "data/generated_levels.h"
#include "gfx/palette.h"

namespace {

constexpr int kMenuAction = 100;
constexpr int kStickAction = 101;
constexpr int kNoAction = -1;

const char *const kButtonNames[] = {
    "up", "down", "left", "right", "fire", "bomb", "pause",
    "start", "one", "two", "training", "erase", "scores"};

// The Android renderer's stepped white triangle, ported to QPainter.
void drawArrow(QPainter &painter, const QRectF &rect, int direction)
{
    const double inset = rect.width() * 0.24;
    const double size = rect.width() - 2.0 * inset;
    const double step = std::max(1.0, size / 6.0);
    const int count = std::max(1, static_cast<int>(size / step));
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::white);
    for (int i = 0; i < count; ++i) {
        const double span = (i + 1) * step * 2.0;
        QRectF spanRect;
        if (direction == 0) {
            spanRect = QRectF(rect.x() + (rect.width() - span) / 2.0,
                              rect.y() + inset + i * step, span, step);
        } else if (direction == 1) {
            spanRect = QRectF(rect.x() + (rect.width() - span) / 2.0,
                              rect.y() + rect.height() - inset - (i + 1) * step,
                              span, step);
        } else if (direction == 2) {
            spanRect = QRectF(rect.x() + inset + i * step,
                              rect.y() + (rect.height() - span) / 2.0, step,
                              span);
        } else {
            spanRect = QRectF(rect.x() + rect.width() - inset - (i + 1) * step,
                              rect.y() + (rect.height() - span) / 2.0, step,
                              span);
        }
        painter.drawRect(spanRect);
    }
}

int buttonIndex(const QString &name)
{
    for (std::size_t i = 0; i < sizeof(kButtonNames) / sizeof(kButtonNames[0]);
         ++i) {
        if (name == QLatin1String(kButtonNames[i])) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

QString dataDirectory()
{
    const QString dir = QDir::homePath() + QStringLiteral("/.local/share/pulsar2");
    QDir().mkpath(dir);
    return dir;
}

QString sailfishDataDirectory()
{
    return QDir::homePath() + QStringLiteral("/.local/share/harbour-pulsar2");
}

}  // namespace

GameItem::GameItem(QQuickItem *parent)
    : QQuickPaintedItem(parent),
      image_(pulsar::gfx::Frame::kWidth, pulsar::gfx::Frame::kHeight,
             QImage::Format_Indexed8)
{
    QVector<QRgb> table;
    const pulsar::gfx::RgbaPalette &palette = pulsar::gfx::rgba_palette();
    for (std::size_t i = 0; i < palette.size(); ++i) {
        table.push_back(static_cast<QRgb>(palette[i]));
    }
    image_.setColorTable(table);
    image_.fill(0);

    setAcceptedMouseButtons(Qt::LeftButton);
    connect(this, &QQuickItem::windowChanged, this,
            [this](QQuickWindow *quickWindow) {
                if (quickWindow) quickWindow->installEventFilter(this);
            });
    loadData();

    timer_.setInterval(20);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &GameItem::tick);
    timer_.start();
}

GameItem::~GameItem()
{
    timer_.stop();
    buzzer_.stop();
}

void GameItem::componentComplete()
{
    QQuickItem::componentComplete();
    if (QQuickWindow *quickWindow = window()) {
        quickWindow->installEventFilter(this);
    }
}

void GameItem::itemChange(ItemChange change, const ItemChangeData &value)
{
    if (change == ItemSceneChange && value.window) {
        value.window->installEventFilter(this);
    }
    QQuickItem::itemChange(change, value);
}

GameItem::ControlRects GameItem::controls() const
{
    ControlRects rects;
    const double w = width();
    const double h = height();
    if (w <= 0.0 || h <= 0.0) return rects;
    const double scale = std::min(w / 320.0, h / 200.0);
    if (scale <= 0.0) return rects;
    rects.game = QRectF((w - 320.0 * scale) / 2.0,
                        (h - 200.0 * scale) / 2.0,
                        320.0 * scale, 200.0 * scale);
    const double leftBand = rects.game.left();
    const double rightBand = w - rects.game.right();
    if (leftBand < scale * 10.0 || rightBand < scale * 10.0) return rects;

    // A single stick disc on the left, as big as the old four squares: one
    // finger, eight directions, and it can slide without lifting.
    const double padButton = 0.9 * std::max(
        scale * 8.0,
        std::min({h * 0.22, scale * 45.0, (w - scale * 4.0) / 3.0}));
    const double control = std::max(
        scale * 8.0,
        std::min({leftBand * 0.34, h * 0.17, scale * 26.0}));
    // Right-handed: stick on the left, fire and menu on the right.  The
    // left-handed layout is the mirror image.
    const double margin = padButton * 0.10;
    const double padSize = 3.0 * padButton;
    const double padX = left_handed_ ? w - margin - padSize : margin;
    rects.pad = QRectF(padX, h - padSize - margin, padSize, padSize);

    const double fire = control * 1.45;
    const double otherLeft = left_handed_ ? margin : rects.game.right();
    const double otherWidth = left_handed_ ? (rects.game.left() - margin)
                                           : rightBand;
    double fireX = otherLeft + (otherWidth - fire) / 2.0;
    fireX = std::max(margin, std::min(fireX, w - fire - scale * 2.0));
    rects.fire = QRectF(fireX, h * 0.54 - fire / 2.0, fire, fire);
    // The finger never lands exactly on the disc: the capture circle is a
    // third larger than what is drawn.
    const double reach = fire * 1.35;
    rects.fire_hit = QRectF(fireX - (reach - fire) / 2.0,
                            h * 0.54 - reach / 2.0, reach, reach);
    rects.menu = QRectF(otherLeft + (otherWidth - control) / 2.0, h * 0.08,
                        control, control);
    rects.valid = true;
    return rects;
}

int GameItem::hitTest(const QPointF &point) const
{
    const ControlRects rects = controls();
    if (!rects.valid) return kNoAction;
    if (rects.menu.contains(point)) return kMenuAction;
    {
        const QPointF d = point - rects.fire_hit.center();
        const double r = rects.fire_hit.width() / 2.0;
        if (d.x() * d.x() + d.y() * d.y() <= r * r) return 4;
    }
    const QPointF offset = point - rects.pad.center();
    const double radius = rects.pad.width() / 2.0;
    if (offset.x() * offset.x() + offset.y() * offset.y() <= radius * radius) {
        return kStickAction;
    }
    return kNoAction;
}

void GameItem::updateStick(const QPointF &point)
{
    const ControlRects rects = controls();
    if (!rects.valid) return;
    const double radius = rects.pad.width() / 2.0;
    if (radius <= 0.0) return;
    QPointF offset = point - rects.pad.center();
    const double length = std::hypot(offset.x(), offset.y());
    if (length > radius) offset *= radius / length;
    stick_ = offset / radius;
}

void GameItem::updateButtons()
{
    buttons_.fill(false);
    for (const auto &entry : touch_actions_) {
        if (entry.second >= 0 && entry.second < 13) {
            buttons_[static_cast<std::size_t>(entry.second)] = true;
        }
    }
    // The stick is analog in the hand but the game takes four directions:
    // a dead zone in the middle, and both axes can be on at once, which is
    // what gives the diagonals.
    constexpr double kDead = 0.30;
    if (stick_.y() < -kDead) buttons_[0] = true;
    if (stick_.y() > kDead) buttons_[1] = true;
    if (stick_.x() < -kDead) buttons_[2] = true;
    if (stick_.x() > kDead) buttons_[3] = true;
}

bool GameItem::eventFilter(QObject *watched, QEvent *event)
{
    if (watched != window() || paused_) {
        return QQuickItem::eventFilter(watched, event);
    }
    const auto accept = [this](int action, bool pressed) {
        if (action == kMenuAction) {
            if (pressed) emit menuRequested();
            touch_actions_[-1] = kMenuAction;
            updateButtons();
            return true;
        }
        if (action >= 0 && action < 13) {
            touch_actions_[-1] = action;
            updateButtons();
            return true;
        }
        return false;
    };

    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd:
    case QEvent::TouchCancel: {
        auto *touch = static_cast<QTouchEvent *>(event);
        bool handled = false;
        if (event->type() == QEvent::TouchCancel) {
            touch_actions_.clear();
            stick_id_ = -1;
            stick_ = QPointF();
            updateButtons();
            return true;
        }
        for (const QTouchEvent::TouchPoint &point : touch->touchPoints()) {
            const int id = point.id();
            const QPointF local = mapFromScene(point.pos());
            if (point.state() == Qt::TouchPointReleased) {
                if (id == stick_id_) {
                    stick_id_ = -1;
                    stick_ = QPointF();
                }
                touch_actions_.erase(id);
                continue;
            }
            if (id == stick_id_) {
                updateStick(local);      // sliding the finger, no lift needed
                handled = true;
                continue;
            }
            const int action = hitTest(local);
            if (action == kStickAction) {
                stick_id_ = id;
                updateStick(local);
                handled = true;
            } else if (action == kMenuAction) {
                if (point.state() == Qt::TouchPointPressed) emit menuRequested();
                touch_actions_[id] = kMenuAction;
                handled = true;
            } else if (action >= 0) {
                touch_actions_[id] = action;
                handled = true;
            } else {
                touch_actions_.erase(id);
            }
        }
        updateButtons();
        if (handled) {
            event->accept();
            return true;
        }
        return false;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseMove:
    case QEvent::MouseButtonRelease: {
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (event->type() == QEvent::MouseButtonRelease) {
            if (touch_actions_.erase(-1) > 0) {
                updateButtons();
                return true;
            }
            return false;
        }
        if (event->type() == QEvent::MouseMove &&
            !(mouse->buttons() & Qt::LeftButton)) {
            return false;
        }
        const int action = hitTest(mapFromScene(mouse->localPos()));
        if (accept(action, event->type() == QEvent::MouseButtonPress)) {
            return true;
        }
        if (touch_actions_.erase(-1) > 0) {
            updateButtons();
            return true;
        }
        return false;
    }
    default:
        return QQuickItem::eventFilter(watched, event);
    }
}

void GameItem::toggleLanguage()
{
    pulsar::i18n::set_language(pulsar::i18n::english()
                                   ? pulsar::i18n::Language::French
                                   : pulsar::i18n::Language::English);
    if (!scores_dir_.isEmpty()) {
        QFile file(scores_dir_ + QStringLiteral("/lang"));
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            file.write(pulsar::i18n::english() ? "en\n" : "fr\n");
        }
    }
    emit languageChanged();
    update();
}

void GameItem::setLeftHanded(bool left)
{
    if (left_handed_ == left) return;
    left_handed_ = left;
    if (!scores_dir_.isEmpty()) {
        QFile file(scores_dir_ + QStringLiteral("/hand"));
        if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
            file.write(left ? "left\n" : "right\n");
        }
    }
    emit handChanged();
    update();
}

QColor GameItem::levelColour(int alpha) const
{
    std::uint8_t index = 6;                       // cyan when nothing is loaded
    const auto &levels = activeData().levels;
    const int level = game_ ? game_->level() : 0;
    if (level >= 0 && static_cast<std::size_t>(level) < levels.size()) {
        index = levels[static_cast<std::size_t>(level)].colour;
    }
    const auto &palette = pulsar::gfx::rgba_palette();
    const std::uint32_t rgba =
        palette[index % static_cast<std::uint8_t>(pulsar::gfx::kPaletteSize)];
    return QColor((rgba >> 16) & 0xFF, (rgba >> 8) & 0xFF, rgba & 0xFF, alpha);
}

void GameItem::drawControls(QPainter &painter, bool playing) const
{
    const ControlRects rects = controls();
    if (!rects.valid) return;

    // The stick is only a small marker: the capture area is the whole disc,
    // so the playfield is not covered by a big ring.
    const QRectF pad = rects.pad;
    const double marker = pad.width() * 0.30;
    const QRectF stickMarker(pad.center().x() - marker / 2.0,
                             pad.center().y() - marker / 2.0, marker, marker);

    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    {
        const bool active = playing && stick_id_ >= 0;
        QPen pen(levelColour(active ? 235 : (playing ? 150 : 90)));
        pen.setWidthF(active ? 3.0 : 2.0);
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(stickMarker);
    }

    if (playing) {
        // Fire disc, as before.
        painter.setPen(QPen(Qt::white, 3));
        painter.setBrush(QColor(220, 0, 0, 230));
        painter.drawEllipse(rects.fire);

    } else {
        // Title and menu: show where to tap, without filling anything.  The
        // fire circle is drawn at the disc size but catches a wider area.
        painter.setPen(QPen(QColor(220, 60, 60, 150), 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(rects.fire.adjusted(1, 1, -1, -1));
    }

    // Menu button: drawn on the title and the menu (the only way to the side
    // menu), but it steps aside while a finger is on the stick or the fire.
    if (stick_id_ < 0 && !buttons_[4]) {
        const QColor blue(0, 0, 140, 110);
        painter.setPen(QPen(Qt::white, 2));
        painter.setBrush(blue);
        painter.drawRect(rects.menu);
        const double barWidth = rects.menu.width() * 0.5;
        const double barHeight = std::max(2.0, rects.menu.height() * 0.10);
        const double gap = rects.menu.height() * 0.12;
        const double barX = rects.menu.center().x() - barWidth / 2.0;
        const double barY = rects.menu.center().y() -
                            (3.0 * barHeight + 2.0 * gap) / 2.0;
        painter.setPen(Qt::NoPen);
        painter.setBrush(Qt::white);
        for (int i = 0; i < 3; ++i) {
            painter.drawRect(QRectF(barX, barY + i * (barHeight + gap),
                                    barWidth, barHeight));
        }
    }
    painter.restore();
}

void GameItem::loadData()
{
    scores_dir_ = dataDirectory();
    {
        QFile lang(scores_dir_ + QStringLiteral("/lang"));
        if (lang.open(QIODevice::ReadOnly | QIODevice::Text)) {
            const QString value = QString::fromUtf8(lang.readAll()).trimmed();
            pulsar::i18n::set_language(value == QStringLiteral("fr")
                                           ? pulsar::i18n::Language::French
                                           : pulsar::i18n::Language::English);
        }
    }
    {
        QFile hand(scores_dir_ + QStringLiteral("/hand"));
        if (hand.open(QIODevice::ReadOnly | QIODevice::Text)) {
            left_handed_ = QString::fromUtf8(hand.readAll()).trimmed() ==
                           QStringLiteral("left");
        }
    }
    const QString sailfish_dir = sailfishDataDirectory();
    QStringList candidates;
    const QString home = QDir::homePath();
    const QString current = QDir::currentPath();
    // Both names work: the standard ~/.local/share/pulsar2 and the Sailfish
    // app-private ~/.local/share/harbour-pulsar2.
    for (const QString &dir : {scores_dir_, sailfish_dir}) {
        candidates << dir + QStringLiteral("/pulsar.bin")
                   << dir + QStringLiteral("/pulsar.k7")
                   << dir + QStringLiteral("/PULSAR.k7");
    }
    candidates << home + QStringLiteral("/pulsar.bin")
               << home + QStringLiteral("/pulsar.k7")
               << home + QStringLiteral("/Documents/pulsar.bin")
               << home + QStringLiteral("/Documents/pulsar.k7")
               << home + QStringLiteral("/Downloads/pulsar.bin")
               << home + QStringLiteral("/Downloads/pulsar.k7")
               << current + QStringLiteral("/pulsar.bin")
               << current + QStringLiteral("/pulsar.k7");

    bool tried = false;
    for (const QString &path : candidates) {
        if (!QFileInfo::exists(path)) {
            continue;
        }
        tried = true;
        pulsar::data::MachineImageInfo info;
        std::string error;
        if (pulsar::data::load_from_machine(path.toStdString(), data_, &info,
                                            error)) {
            loaded_original_ = true;
            load_error_.clear();
            break;
        }
        load_error_ = QString::fromStdString(error);
    }

    if (!loaded_original_) {
        const std::uint32_t seed = static_cast<std::uint32_t>(
            QDateTime::currentMSecsSinceEpoch() / 1000);
        pulsar::data::generate_game_data(data_, seed);
        data_.generated = true;
        data_.fixture = false;
        if (load_error_.isEmpty()) {
            load_error_ = QStringLiteral(
                              "Aucun pulsar.bin : niveaux generes. Placez "
                              "pulsar.bin dans ") +
                          scores_dir_ + QStringLiteral(
                              " (ou ~/.local/share/harbour-pulsar2)");
        }
    }

    game_.reset(new pulsar::game::Game(data_));
    selectHighScores(data_.generated);
    if (data_.generated) {
        game_->set_level_grower([this] {
            pulsar::data::append_generated_group(data_);
        });
    }

    if (!buzzer_.init()) {
        load_error_ += QStringLiteral(" (audio indisponible)");
    }
    buzzer_.set_volume(static_cast<float>(volume_));
}

int GameItem::state() const
{
    return game_ ? static_cast<int>(game_->state()) : 0;
}

QString GameItem::code() const
{
    if (!game_) return QString();
    const pulsar::data::GameData &data = activeData();
    if (!data.generation.active) return QString();
    return QString::fromStdString(
        pulsar::data::seed_code(data.generation.seed));
}

bool GameItem::nameEntry() const
{
    return game_ && game_->state() == pulsar::game::State::NameEntry;
}

void GameItem::setButton(const QString &name, bool pressed)
{
    const int index = buttonIndex(name);
    if (index >= 0) {
        buttons_[static_cast<std::size_t>(index)] = pressed;
    }
}

void GameItem::tapStart()
{
    tap_start_ = true;
}

void GameItem::tapPause()
{
    tap_pause_ = true;
}

void GameItem::setPaused(bool paused)
{
    if (paused_ == paused) return;
    paused_ = paused;
    if (paused_) {
        timer_.stop();
        buzzer_.stop();
    } else {
        timer_.start();
    }
}

void GameItem::menuChoice(int choice)
{
    menu_choice_ = choice;
}

void GameItem::submitName(const QString &name)
{
    typed_ = name.toUtf8().toStdString();
    tap_start_ = true;
}

void GameItem::setVolume(double volume)
{
    volume_ = std::max(0.0, std::min(1.0, volume));
    buzzer_.set_volume(static_cast<float>(volume_));
    emit volumeChanged();
}

void GameItem::setMuted(bool muted)
{
    if (muted_ == muted) return;
    muted_ = muted;
    if (muted_) buzzer_.stop();
    emit mutedChanged();
}

const pulsar::data::GameData &GameItem::activeData() const
{
    return showing_generated_ ? generated_data_ : data_;
}

void GameItem::tick()
{
    if (!game_) return;

    pulsar::game::Input input;
    input.up = buttons_[0];
    input.down = buttons_[1];
    input.left = buttons_[2];
    input.right = buttons_[3];
    input.fire = buttons_[4] || tap_start_;
    input.bomb = buttons_[5];
    input.pause = buttons_[6] || tap_pause_;
    input.start = buttons_[7] || tap_start_;
    input.one = buttons_[8] || menu_choice_ == 1;
    input.two = buttons_[9] || menu_choice_ == 2;
    input.training = buttons_[10] || menu_choice_ == 3;
    input.erase = buttons_[11];
    input.scores = buttons_[12];
    input.text = typed_;
    typed_.clear();
    tap_start_ = false;
    tap_pause_ = false;
    menu_choice_ = 0;

    game_->update(input);
    if (const int sound = game_->take_sound()) {
        if (!muted_) buzzer_.play(sound);
    }
    if (game_->take_scores_dirty()) saveScores();

    game_->render(frame_);
    std::copy(frame_.pixels.begin(), frame_.pixels.end(), image_.bits());
    update();
    emitStateIfChanged();
}

void GameItem::paint(QPainter *painter)
{
    painter->fillRect(0, 0, static_cast<int>(width()),
                      static_cast<int>(height()), Qt::black);
    if (image_.isNull()) return;
    const double scale = std::min(width() / 320.0, height() / 200.0);
    const double w = 320.0 * scale;
    const double h = 200.0 * scale;
    const QRectF target((width() - w) / 2.0, (height() - h) / 2.0, w, h);
    painter->setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter->drawImage(target, image_);
    // In play the controls are drawn for real; on the title and the menu only
    // the stick marker and a transparent fire ring show where to touch, so a
    // finger can start the game or move the difficulty slider.
    // Paused keeps the controls drawn: the MENU button is the way back.
    const int st = state();
    const bool in_game = st == static_cast<int>(pulsar::game::State::Playing) ||
                         st == static_cast<int>(pulsar::game::State::Paused);
    const bool demo = game_ && game_->demo();
    drawControls(*painter, in_game && !demo);
}

bool GameItem::selectHighScores(bool generated)
{
    scores_ = {};
    const QString name =
        generated ? QStringLiteral("/highscores-generated")
                  : QStringLiteral("/highscores");
    const QStringList paths = {
        scores_dir_ + name,
        sailfishDataDirectory() + name,
    };
    QFile file;
    for (const QString &path : paths) {
        file.setFileName(path);
        if (file.open(QIODevice::ReadOnly | QIODevice::Text)) break;
    }
    if (file.isOpen()) {
        QTextStream stream(&file);
        int slot = 0;
        while (slot < pulsar::game::kHighScoreCount && !stream.atEnd()) {
            const QString line = stream.readLine();
            if (line.isEmpty()) continue;
            const int space = line.indexOf(QLatin1Char(' '));
            if (space <= 0) continue;
            const int score = line.left(space).toInt();
            const QString name = line.mid(space + 1);
            std::snprintf(scores_[static_cast<std::size_t>(slot)].name,
                          sizeof(scores_[static_cast<std::size_t>(slot)].name),
                          "%s", name.toUtf8().constData());
            scores_[static_cast<std::size_t>(slot)].score = score;
            ++slot;
        }
    }
    if (game_) game_->set_highscores(scores_);
    return generated;
}

void GameItem::loadScores(bool generated)
{
    selectHighScores(generated);
}

void GameItem::saveScores()
{
    if (!game_) return;
    const bool generated = showing_generated_ || showing_port_ || data_.generated;
    const QString path =
        scores_dir_ + (generated ? QStringLiteral("/highscores-generated")
                                 : QStringLiteral("/highscores"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) return;
    QTextStream stream(&file);
    const auto &table = game_->highscores();
    for (const auto &entry : table) {
        if (!entry.name[0]) continue;
        stream << entry.score << ' ' << QString::fromUtf8(entry.name) << '\n';
    }
}

void GameItem::useGenerated(std::uint32_t seed, bool keep_graphics)
{
    if (!game_) return;
    if (showing_port_) {
        pulsar::data::generate_game_data(port_data_, seed, false);
        game_->use_data(port_data_);
        game_->set_level_grower([this] {
            pulsar::data::append_generated_group(port_data_);
        });
        loadScores(true);
        return;
    }
    if (data_.generated) {
        pulsar::data::generate_game_data(data_, seed);
        game_->use_data(data_);
        game_->set_level_grower([this] {
            pulsar::data::append_generated_group(data_);
        });
        showing_generated_ = false;
    } else {
        if (!generated_ready_) {
            generated_data_.sprites = data_.sprites;
            generated_data_.text = data_.text;
            generated_ready_ = true;
        }
        pulsar::data::generate_game_data(generated_data_, seed, keep_graphics);
        game_->use_data(generated_data_);
        game_->set_level_grower([this] {
            pulsar::data::append_generated_group(generated_data_);
        });
        showing_generated_ = true;
    }
    loadScores(true);
}

bool GameItem::applyCode(const QString &code)
{
    std::uint32_t seed = 0;
    if (!pulsar::data::parse_seed_code(code.toStdString(), seed)) {
        return false;
    }
    saveScores();
    useGenerated(seed, true);
    emitStateIfChanged();
    emit codeChanged();
    return true;
}

void GameItem::newLevels()
{
    std::uint32_t seed = static_cast<std::uint32_t>(
        QDateTime::currentMSecsSinceEpoch() / 1000);
    if (seed == activeData().generation.seed) ++seed;
    saveScores();
    useGenerated(seed, true);
    emitStateIfChanged();
    emit codeChanged();
}

void GameItem::toggleVersion()
{
    if (!game_ || data_.generated) return;
    saveScores();
    if (!showing_port_) {
        if (!port_ready_) {
            pulsar::data::generate_game_data(
                port_data_, static_cast<std::uint32_t>(
                                QDateTime::currentMSecsSinceEpoch() / 1000),
                false);
            port_ready_ = true;
        }
        game_->use_data(port_data_);
        game_->set_level_grower([this] {
            pulsar::data::append_generated_group(port_data_);
        });
        showing_port_ = true;
        showing_generated_ = false;
        loadScores(true);
    } else {
        game_->use_data(data_);
        game_->set_level_grower(nullptr);
        showing_port_ = false;
        loadScores(data_.generated);
    }
    emitStateIfChanged();
    emit codeChanged();
    emit versionChanged();
}

void GameItem::switchMode()
{
    if (!game_ || data_.generated) return;
    saveScores();
    if (showing_port_) {
        game_->use_data(data_);
        game_->set_level_grower(nullptr);
        showing_port_ = false;
        loadScores(false);
    } else if (showing_generated_) {
        game_->use_data(data_);
        game_->set_level_grower(nullptr);
        showing_generated_ = false;
        loadScores(false);
    } else {
        if (!generated_ready_) {
            generated_data_.sprites = data_.sprites;
            generated_data_.text = data_.text;
            generated_ready_ = true;
        }
        pulsar::data::generate_game_data(
            generated_data_, static_cast<std::uint32_t>(
                                 QDateTime::currentMSecsSinceEpoch() / 1000),
            true);
        game_->use_data(generated_data_);
        game_->set_level_grower([this] {
            pulsar::data::append_generated_group(generated_data_);
        });
        showing_generated_ = true;
        loadScores(true);
    }
    emitStateIfChanged();
    emit codeChanged();
}

void GameItem::emitStateIfChanged()
{
    const int current = state();
    if (current != last_state_) {
        last_state_ = current;
        emit stateChanged();
    }
    const QString currentCode = code();
    if (currentCode != last_code_) {
        last_code_ = currentCode;
        emit codeChanged();
    }
}
