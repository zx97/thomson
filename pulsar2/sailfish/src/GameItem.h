// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// Sailfish frontend: the game core rendered into a QQuickPaintedItem.
//
// No SDL video, no Wayland window management: QML/Silica owns the window,
// fullscreen, landscape orientation and the back/close gesture.  The item
// only advances the game on a 20 ms timer and paints the indexed frame.

#pragma once

#include <QImage>
#include <QPointF>
#include <QQuickPaintedItem>
#include <QRectF>
#include <QString>
#include <QTimer>

#include <array>
#include <map>
#include <memory>

#include "data/game_data.h"
#include "game/game.h"
#include "i18n.h"
#include "gfx/frame.h"
#include "platform/sdl3_audio.h"

class GameItem : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(int state READ state NOTIFY stateChanged)
    Q_PROPERTY(QString code READ code NOTIFY codeChanged)
    Q_PROPERTY(bool nameEntry READ nameEntry NOTIFY stateChanged)
    Q_PROPERTY(QString loadError READ loadError CONSTANT)
    Q_PROPERTY(bool canSwitch READ canSwitch CONSTANT)
    Q_PROPERTY(bool generatedSeries READ generatedSeries NOTIFY stateChanged)
    Q_PROPERTY(bool portVersion READ portVersion NOTIFY versionChanged)
    Q_PROPERTY(bool leftHanded READ leftHanded NOTIFY handChanged)
    Q_PROPERTY(bool english READ english NOTIFY languageChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY mutedChanged)

public:
    explicit GameItem(QQuickItem *parent = nullptr);
    ~GameItem() override;

    void paint(QPainter *painter) override;

    // Touches are handled here, not by QML MouseAreas: the controls are drawn
    // and hit-tested exactly like the Android SDL renderer, with multi-touch.
    bool eventFilter(QObject *watched, QEvent *event) override;
    void componentComplete() override;
    void itemChange(ItemChange change, const ItemChangeData &value) override;

    int state() const;
    QString code() const;
    bool nameEntry() const;
    QString loadError() const { return load_error_; }
    bool canSwitch() const { return loaded_original_; }
    bool generatedSeries() const {
        return data_.generated || showing_generated_ || showing_port_;
    }
    bool portVersion() const { return showing_port_; }
    bool leftHanded() const { return left_handed_; }
    bool english() const { return pulsar::i18n::english(); }
    double volume() const { return volume_; }
    bool muted() const { return muted_; }

    void setVolume(double volume);
    void setMuted(bool muted);

    // Touch controls.  `name` is up/down/left/right/fire/bomb/pause/start/
    // one/two/training/erase/scores.
    Q_INVOKABLE void setButton(const QString &name, bool pressed);
    Q_INVOKABLE void tapStart();
    Q_INVOKABLE void tapPause();
    Q_INVOKABLE void setPaused(bool paused);
    Q_INVOKABLE void menuChoice(int choice);   // 1 one player, 2 two, 3 practice
    Q_INVOKABLE void submitName(const QString &name);

    // Generated levels: share code, new series, original <-> generated.
    Q_INVOKABLE bool applyCode(const QString &code);
    Q_INVOKABLE void newLevels();
    Q_INVOKABLE void switchMode();
    // Switch the whole game between the user's binary and the port's own set
    // (generated levels and placeholder sprites), like the V key.
    Q_INVOKABLE void toggleVersion();
    // Left-handed layout: the stick goes to the right, fire and menu left.
    Q_INVOKABLE void setLeftHanded(bool left);
    Q_INVOKABLE void toggleLanguage();

signals:
    void stateChanged();
    void codeChanged();
    void volumeChanged();
    void mutedChanged();
    void menuRequested();
    void versionChanged();
    void handChanged();
    void languageChanged();

private slots:
    void tick();

private:
    struct ControlRects {
        QRectF game;
        QRectF pad;      // bounding square of the stick disc (capture area)
        QRectF fire;     // the red disc as drawn
        QRectF fire_hit; // the larger circle that catches the finger
        QRectF menu;
        bool valid = false;
    };

    ControlRects controls() const;
    int hitTest(const QPointF &point) const;
    void updateStick(const QPointF &point);
    void updateButtons();
    void drawControls(QPainter &painter, bool playing) const;
    QColor levelColour(int alpha) const;

    void loadData();
    void loadScores(bool generated);
    void saveScores();
    bool selectHighScores(bool generated);
    const pulsar::data::GameData &activeData() const;
    void useGenerated(std::uint32_t seed, bool keep_graphics);
    void emitStateIfChanged();

    pulsar::data::GameData data_;
    pulsar::data::GameData generated_data_;
    std::unique_ptr<pulsar::game::Game> game_;
    pulsar::gfx::Frame frame_;
    QImage image_;
    QTimer timer_;
    pulsar::platform::Buzzer buzzer_;

    std::array<pulsar::game::HighScore, pulsar::game::kHighScoreCount> scores_{};

    std::array<bool, 13> buttons_{};
    bool tap_start_ = false;
    bool tap_pause_ = false;
    int menu_choice_ = 0;
    std::string typed_;

    std::map<int, int> touch_actions_;
    bool left_handed_ = false;
    int stick_id_ = -1;          // the finger driving the stick, or -1
    QPointF stick_;              // its offset from the centre, -1..1
    pulsar::data::GameData port_data_;
    bool port_ready_ = false;
    bool showing_port_ = false;
    bool loaded_original_ = false;
    bool generated_ready_ = false;
    bool showing_generated_ = false;
    double volume_ = 1.0;
    bool muted_ = false;
    bool paused_ = false;
    QString load_error_;
    QString scores_dir_;
    int last_state_ = -1;
    QString last_code_;
};
