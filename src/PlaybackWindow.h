// Watching what was recorded, by leolink here or by the camera on its card.
#pragma once

#include <functional>

#include <QDialog>
#include <QList>
#include <QPointer>
#include <QTimer>

#include "Config.h"
#include "EventLog.h"
#include "Footage.h"

class QCalendarWidget;
class QComboBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTableWidget;
class QToolButton;
class TestPlayback;

namespace leolink {

class ClipSaver;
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
/// and as a list, and a player that goes from one recording to the next. What
/// the event log says of that day is marked on the timeline, wherever the
/// footage comes from.
class PlaybackWindow : public QDialog {
    Q_OBJECT
    friend class ::TestPlayback;

public:
    PlaybackWindow(const QList<FootageCamera> &cameras, EventLog *log, const QString &hwdec,
                   QWidget *parent = nullptr);
    ~PlaybackWindow() override;

    /// The cameras to choose from. The one chosen stays, if it is still there.
    void setCameras(const QList<FootageCamera> &cameras);

    /// Shows a camera's footage of the day `when` is in, and plays from there.
    /// With no `when`, today, and nothing plays until asked.
    void showCamera(const QString &cameraId, const QDateTime &when = {});
    /// Goes to the camera's latest recording and shows its first picture,
    /// paused: on this computer, or if it has none, on the camera's card.
    void showLatest(const QString &cameraId);
    /// The camera that is shown.
    QString cameraId() const;
    /// Plays what there is of an event, from a little before it: on this
    /// computer, or else on the camera's card. Nothing else is played instead.
    void showEvent(const QString &cameraId, const QDateTime &time);

    /// Fetches the recording chosen in the list, from a card, or saves the
    /// clip between the two marks. The buttons reach these once a place has
    /// been picked; public so a test can do without the file dialog.
    void downloadTo(const QString &target);
    void saveClipTo(const QString &target);

    /// Ends playback and a saving in progress as well as closing.
    void done(int result) override;

protected:
    void changeEvent(QEvent *event) override;

private:
    QWidget *buildChoice();
    QWidget *buildPlayer(const QString &hwdec);

    /// Another camera, or another place.
    void changeSource();
    void changeStream();
    void changeDay(const QDate &day);
    /// Moves the calendar along, without it counting as a choice.
    void showDay(const QDate &day);
    /// Has ask() put the questions that are open, once the choice has settled:
    /// a card is not to be logged into for every row an arrow key goes over.
    void askSoon();
    void ask();
    void onDaysFound(const QList<QDate> &days);
    /// Chooses this computer (0) or the card (1), without it counting as a choice.
    void lookIn(int place);
    void markDays(const QList<QDate> &days);
    /// Goes on with showLatest(): to the last of these days, or to the card.
    void latestOf(const QList<QDate> &days);
    void sayNothingHere();
    void onClipsFound(const QDate &day, const QList<FootageClip> &clips);
    /// Where to play an event from, a little before it; not valid without footage.
    QDateTime momentOf(const QDateTime &time, const QDateTime &end) const;
    /// The day's list is there, or cannot be had: plays what showEvent() asked for.
    void playEvent(const QString &error = {});
    void onDayAfterFound(const QDate &day);
    void onFailed(const QString &reason);
    void onOpenFailed(const QString &reason);

    /// Plays from `when`, or from the next footage after it, on whatever day.
    /// Where today's list ends, or before anything was found, the list is
    /// asked for once more first, unless \a refreshed says it just was.
    void playFrom(const QDateTime &when, bool refreshed = false);
    /// Whether the day may have more by now than its list says.
    bool isStale() const;
    /// Plays one of the day's clips, from `when` or its beginning.
    void playClip(int index, const QDateTime &when = {});
    void onOpened(const FootageClip &clip, const QString &address);
    void onLoaded();
    void onPosition(double seconds);
    void seek();
    void onEnd(const QString &reason);
    /// To the footage after the one that plays, on whatever day. The day's list
    /// may be older than that: \a refreshed, it has just been asked for again.
    void playNext(bool refreshed = false);
    void nothingMore();
    void playPrevious();
    void skip(int seconds);
    void togglePause();

    /// Reads the camera's events; later ones come through the log's signals.
    void readEvents();
    void onEvent(const EventEntry &entry);
    /// Shows those of the day that the filter lets through.
    void showEvents();
    /// The names of what was seen between two moments, each once.
    QString seen(qint64 from, qint64 to) const;
    /// Names what was seen at the moment one is at.
    void nameEvents();
    /// To an event that there is footage of, from a little before it.
    void playNextEvent(bool refreshed = false);
    void playPreviousEvent();
    void setPaused(bool paused);
    void stop();

    /// Where in the day's clips the one that plays is, or -1.
    int currentIndex() const;
    void updateButtons();
    enum class Tone { Neutral, Good, Bad };
    void say(const QString &text, Tone tone = Tone::Neutral);

    /// Marks one end of the clip to be saved, where one is.
    void setClipEnd(QDateTime &end);
    void showClip();
    bool canSaveClip() const;
    /// What is to be saved, settled now: playing goes on while the file dialog
    /// is open, and with it the list and the day. Empty if there is nothing.
    using Saving = std::function<void(const QString &target)>;
    Saving downloading();
    Saving savingClip();
    /// Asks where to, and starts it; `suggested` is a file's name.
    void askWhere(const Saving &saving, const QString &title, const QString &suggested,
                  const QString &filter);
    void save(const Saving &saving, const QString &target);
    void onDownload();
    void onSaveClip();
    void onSaved(const QString &target, const QString &error);

    QList<FootageCamera> m_cameras;
    QPointer<FootageSource> m_source;
    QTimer m_settle;              ///< runs until ask()
    bool m_askDays{false};
    bool m_askClips{false};
    QDate m_day;
    QList<FootageClip> m_clips;   ///< of m_day
    QDateTime m_listed;           ///< when m_clips was found; not valid before that
    QDateTime m_playWhenFound;    ///< what playFrom() was asked for, on a day not yet known
    QDateTime m_eventAsked;       ///< by showEvent(), while the day is not yet known
    /// How far showLatest() has got: it looks for the day, it is on it and
    /// waits for the list, or there is no such day.
    enum class Latest { No, Looking, OnTheDay, Nowhere };
    Latest m_latest{Latest::No};
    FootageClip m_current;        ///< what plays, or is about to
    QDateTime m_from;             ///< where in m_current it is to begin
    QDateTime m_begun;            ///< where the player was told to begin
    QDateTime m_at;               ///< where one is; the timeline ends with the day, this does not
    /// How far m_current has got. The player's events are late, and only mean
    /// m_current once the player was given it.
    enum class Stage { Idle, Asked, Opening, Playing, Ended };
    Stage m_stage{Stage::Idle};
    bool m_goingOn{false};        ///< playNext() waits for an answer
    /// Set while playNext() is on its way to another day: what comes after this.
    QDateTime m_onward;
    bool m_nextEvent{false};      ///< playNextEvent() waits for the day's list
    bool m_paused{false};

    EventLog *m_log{nullptr};
    QList<EventEntry> m_events;   ///< the camera's, oldest first
    QString m_eventsOf;           ///< the camera m_events are of
    /// One of m_day that the filter lets through, in milliseconds: every
    /// recording is compared with every one of them.
    struct Seen {
        qint64 from;
        qint64 to;
        QStringList names;
    };
    QList<Seen> m_shown;
    QList<QDateTime> m_moments;   ///< where to play from for those with footage, in order

    QComboBox *m_camera{nullptr};
    QComboBox *m_place{nullptr};
    QComboBox *m_stream{nullptr};
    QWidget *m_streamLabel{nullptr};
    QComboBox *m_filter{nullptr};
    QCalendarWidget *m_calendar{nullptr};
    QTableWidget *m_table{nullptr};
    MpvWidget *m_player{nullptr};
    Timeline *m_timeline{nullptr};
    QLabel *m_clock{nullptr};
    QLabel *m_seen{nullptr};
    QToolButton *m_playButton{nullptr};
    QList<QToolButton *> m_moving;   ///< buttons that need something playing
    QList<QToolButton *> m_eventButtons;
    QPushButton *m_downloadButton{nullptr};
    QProgressBar *m_progress{nullptr};
    QLabel *m_status{nullptr};

    QDateTime m_clipFrom;
    QDateTime m_clipTo;
    ClipSaver *m_saver{nullptr};
    QLabel *m_clip{nullptr};
    QList<QPushButton *> m_clipButtons;
    QPushButton *m_saveButton{nullptr};
    QPushButton *m_cancelButton{nullptr};
};

} // namespace leolink
