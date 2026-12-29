// Watching what was recorded, by leolink here or by the camera on its card.
#pragma once

#include <QDialog>
#include <QList>
#include <QPointer>

#include "Config.h"
#include "Footage.h"

class QCalendarWidget;
class QComboBox;
class QLabel;
class QNetworkReply;
class QProgressBar;
class QPushButton;
class QSaveFile;
class QTableWidget;
class QToolButton;

namespace leolink {

class MpvWidget;
class Timeline;

/// A camera, and where on this computer its recordings are.
struct FootageCamera {
    CameraConfig camera;
    QString archiveDir;    ///< the round-the-clock archive
    QString eventDir;      ///< recordings of single events, of every camera
    QString eventPrefix;   ///< what this camera's begin with
};

/// A calendar with the days that have footage, the chosen day as a timeline
/// and as a list, and a player that goes from one recording to the next.
class PlaybackWindow : public QDialog {
    Q_OBJECT

public:
    PlaybackWindow(const QList<FootageCamera> &cameras, const QString &hwdec,
                   QWidget *parent = nullptr);
    ~PlaybackWindow() override;

    /// Shows a camera's footage of the day `when` is in, and plays from there.
    /// With no `when`, today, and nothing plays until asked.
    void showCamera(const QString &cameraId, const QDateTime &when = {});

    /// Fetches `recording` into `target`. The Download… button reaches this
    /// once a place has been picked; public so a test can drive it without the
    /// file dialog.
    void downloadTo(const Recording &recording, const QString &target);

    /// Ends playback and a download in progress as well as closing.
    void done(int result) override;

private:
    QWidget *buildChoice();
    QWidget *buildPlayer(const QString &hwdec);

    /// Another camera, another place, or another stream.
    void changeSource();
    void changeDay(const QDate &day);
    void findDays();
    void onDaysFound(const QList<QDate> &days);
    void onClipsFound(const QDate &day, const QList<FootageClip> &clips);
    void onFailed(const QString &reason);

    /// Plays from `when`, or from the next footage after it, on whatever day.
    void playFrom(QDateTime when);
    void playClip(int index);
    void onOpened(const FootageClip &clip, const QString &address);
    void onPosition(double seconds);
    void onEnd(const QString &reason);
    /// To the footage after the one that plays. False if that was the last.
    bool playNext();
    void playPrevious();
    void skip(int seconds);
    void togglePause();
    void setPaused(bool paused);
    void stop();

    /// Where in the day's clips the one that plays is, or -1.
    int currentIndex() const;
    void updateButtons();
    enum class Tone { Neutral, Good, Bad };
    void say(const QString &text, Tone tone = Tone::Neutral);

    void onDownload();
    /// Puts the file in its place, or drops it if there was an error, and says so.
    void finishDownload(QString error);
    /// Ends a download in progress and removes its half-written file.
    void cancelDownload();

    QList<FootageCamera> m_cameras;
    QPointer<FootageSource> m_source;
    QDate m_day;
    QList<QDate> m_days;          ///< with footage, in the month shown
    QList<FootageClip> m_clips;   ///< of m_day
    QDateTime m_playWhenFound;    ///< what playFrom() was asked for, on a day not yet known
    FootageClip m_current;        ///< what plays, or is about to
    QDateTime m_from;             ///< where in m_current it is to begin
    bool m_loading{false};        ///< m_current was asked for and does not play yet
    bool m_paused{false};

    QComboBox *m_camera{nullptr};
    QComboBox *m_place{nullptr};
    QComboBox *m_stream{nullptr};
    QWidget *m_streamLabel{nullptr};
    QCalendarWidget *m_calendar{nullptr};
    QTableWidget *m_table{nullptr};
    MpvWidget *m_player{nullptr};
    Timeline *m_timeline{nullptr};
    QLabel *m_clock{nullptr};
    QToolButton *m_playButton{nullptr};
    QList<QToolButton *> m_moving;   ///< buttons that need something playing
    QPushButton *m_downloadButton{nullptr};
    QProgressBar *m_progress{nullptr};
    QLabel *m_status{nullptr};

    QNetworkReply *m_download{nullptr};
    /// Set for as long as a download lasts. Written beside the chosen name and
    /// put in its place only once the whole recording is in, so an old file of
    /// that name survives a failure.
    QSaveFile *m_target{nullptr};
};

} // namespace leolink
