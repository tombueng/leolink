#include "PlaybackWindow.h"

#include <algorithm>
#include <iterator>
#include <utility>

#include <QAction>
#include <QCalendarWidget>
#include <QComboBox>
#include <QEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QStandardPaths>
#include <QStyle>
#include <QTableWidget>
#include <QTextCharFormat>
#include <QToolButton>
#include <QVariantList>
#include <QVBoxLayout>

#include "ClipSaver.h"
#include "DetectionKind.h"
#include "MpvWidget.h"
#include "ReolinkClient.h"
#include "SegmentBuffer.h"
#include "Timeline.h"

namespace leolink {

PlaybackWindow::PlaybackWindow(const QList<FootageCamera> &cameras, EventLog *log, const QString &hwdec,
                               QWidget *parent)
    : QDialog(parent), m_day(QDate::currentDate()), m_log(log)
{
    setWindowTitle(tr("Recordings"));
    setWindowFlag(Qt::WindowMinMaxButtonsHint);
    resize(1100, 680);

    auto *split = new QSplitter(this);
    split->addWidget(buildChoice());
    split->addWidget(buildPlayer(hwdec));
    split->setStretchFactor(1, 1);
    split->setChildrenCollapsible(false);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(split, 1);
    m_progress = new QProgressBar(this);
    m_progress->setFixedWidth(220);
    m_progress->setAccessibleName(tr("Saving"));
    m_progress->hide();
    m_cancelButton = new QPushButton(tr("Cancel"), this);
    m_cancelButton->setAutoDefault(false);
    m_cancelButton->hide();
    auto *bottom = new QHBoxLayout;
    bottom->addWidget(m_status, 1);
    bottom->addWidget(m_progress);
    bottom->addWidget(m_cancelButton);
    layout->addLayout(bottom);

    m_saver = new ClipSaver(this);
    connect(m_saver, &ClipSaver::progress, this, [this](int percent) {
        m_progress->setMaximum(percent < 0 ? 0 : 100);
        m_progress->setValue(qMax(0, percent));
    });
    connect(m_saver, &ClipSaver::finished, this, &PlaybackWindow::onSaved);
    connect(m_cancelButton, &QPushButton::clicked, this, [this] {
        m_saver->cancel();
        updateButtons();
        say(tr("Cancelled."));
    });
    m_settle.setSingleShot(true);
    connect(m_log, &EventLog::appended, this, &PlaybackWindow::onEvent);
    connect(m_log, &EventLog::updated, this, &PlaybackWindow::onEvent);
    connect(&m_settle, &QTimer::timeout, this, &PlaybackWindow::ask);
    setCameras(cameras);
    updateButtons();
}

PlaybackWindow::~PlaybackWindow() = default;

QWidget *PlaybackWindow::buildChoice()
{
    auto *box = new QWidget(this);
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);

    m_camera = new QComboBox(box);
    m_place = new QComboBox(box);
    m_place->addItem(tr("This computer"));
    m_place->addItem(tr("The camera's SD card"));
    m_stream = new QComboBox(box);
    m_stream->addItem(tr("Main stream"), QStringLiteral("main"));
    m_stream->addItem(tr("Sub stream"), QStringLiteral("sub"));
    // Named by labels: on Linux a screen reader gets a drop-down's name from
    // nowhere else.
    auto *choices = new QFormLayout;
    choices->addRow(tr("Camera"), m_camera);
    choices->addRow(tr("Stored on"), m_place);
    choices->addRow(tr("Stream"), m_stream);
    m_streamLabel = choices->labelForField(m_stream);
    m_filter = new QComboBox(box);
    m_filter->addItem(tr("All events"), QString());
    for (const QString &sort : eventSorts())
        m_filter->addItem(detectionName(sort), sort);
    choices->addRow(tr("Events"), m_filter);
    connect(m_filter, &QComboBox::currentIndexChanged, this, &PlaybackWindow::showEvents);
    layout->addLayout(choices);
    for (QComboBox *choice : {m_camera, m_place})
        connect(choice, &QComboBox::currentIndexChanged, this, &PlaybackWindow::changeSource);
    connect(m_stream, &QComboBox::currentIndexChanged, this, &PlaybackWindow::changeStream);

    m_calendar = new QCalendarWidget(box);
    m_calendar->setMaximumDate(QDate::currentDate());
    m_calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    layout->addWidget(m_calendar);
    connect(m_calendar, &QCalendarWidget::selectionChanged, this,
            [this] { changeDay(m_calendar->selectedDate()); });
    connect(m_calendar, &QCalendarWidget::currentPageChanged, this, [this] {
        // Someone looks around by hand: they are not to be taken elsewhere.
        if (std::exchange(m_latest, Latest::No) != Latest::No && m_listed.isValid() && m_clips.isEmpty())
            sayNothingHere();
        m_askDays = true;
        askSoon();
    });

    m_table = new QTableWidget(box);
    m_table->setTabKeyNavigation(false);   // Tab goes on to the next widget, not the next cell
    m_table->setColumnCount(4);
    m_table->setHorizontalHeaderLabels({tr("Start"), tr("Length"), tr("Size"), tr("Events")});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setStretchLastSection(true);
    box->setMinimumWidth(m_table->fontMetrics().horizontalAdvance(QLatin1Char('0')) * 40);
    layout->addWidget(m_table, 1);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &PlaybackWindow::updateButtons);
    // Double click, or Enter.
    connect(m_table, &QTableWidget::cellActivated, this, [this](int row, int) {
        if (row < m_clips.size())
            playClip(row);
    });

    m_downloadButton = new QPushButton(tr("Download…"), box);
    m_downloadButton->setAutoDefault(false);   // Enter in the list plays, and nothing else
    connect(m_downloadButton, &QPushButton::clicked, this, &PlaybackWindow::onDownload);
    layout->addWidget(m_downloadButton);
    return box;
}

QWidget *PlaybackWindow::buildPlayer(const QString &hwdec)
{
    auto *box = new QWidget(this);
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);

    m_player = new MpvWidget(box);
    m_player->setMinimumSize(320, 180);
    m_player->setCommonOptions(hwdec);
    // A camera's certificate is its own; see HttpApiLink::secure().
    m_player->setOption(QStringLiteral("tls-verify"), QStringLiteral("no"));
    layout->addWidget(m_player, 1);
    connect(m_player, &MpvWidget::fileLoaded, this, &PlaybackWindow::onLoaded);
    connect(m_player, &MpvWidget::positionChanged, this, &PlaybackWindow::onPosition);
    connect(m_player, &MpvWidget::endOfFile, this,
            [this](const QString &reason, bool superseded) {
                if (!superseded)
                    onEnd(reason);
            });

    m_timeline = new Timeline(box);
    layout->addWidget(m_timeline);
    connect(m_timeline, &Timeline::picked, this,
            [this](const QDateTime &when, bool stepped) {
                // A step back over a gap would come out where it started.
                if (stepped && m_at.isValid())
                    skip(int(m_at.secsTo(when)));
                else
                    playFrom(when);
            });

    auto *row = new QHBoxLayout;
    layout->addLayout(row);
    const auto button = [&](QStyle::StandardPixmap icon, const QString &name, auto slot) {
        auto *b = new QToolButton(box);
        b->setIcon(style()->standardIcon(icon));
        b->setToolTip(name);
        b->setAccessibleName(name);
        connect(b, &QToolButton::clicked, this, slot);
        row->addWidget(b);
        return b;
    };
    m_moving << button(QStyle::SP_MediaSkipBackward, tr("Previous recording"),
                       [this] { playPrevious(); })
             << button(QStyle::SP_MediaSeekBackward, tr("Back 10 seconds"), [this] { skip(-10); });
    m_playButton = button(QStyle::SP_MediaPlay, tr("Play"), [this] { togglePause(); });
    m_moving << button(QStyle::SP_MediaSeekForward, tr("Forward 10 seconds"), [this] { skip(10); })
             << button(QStyle::SP_MediaSkipForward, tr("Next recording"), [this] { playNext(); });

    row->addSpacing(8);
    m_eventButtons << button(QStyle::SP_ArrowBack, tr("Previous event"),
                             [this] { playPreviousEvent(); })
                   << button(QStyle::SP_ArrowForward, tr("Next event"),
                             [this] { playNextEvent(); });

    m_clock = new QLabel(box);
    m_seen = new QLabel(box);
    row->addSpacing(8);
    row->addWidget(m_clock);
    row->addWidget(m_seen);
    row->addStretch(1);

    auto *speed = new QComboBox(box);
    for (const double factor : {0.25, 0.5, 1.0, 2.0, 4.0, 8.0, 16.0})
        speed->addItem(QLocale().toString(factor) + QStringLiteral("×"), factor);
    speed->setCurrentIndex(2);
    connect(speed, &QComboBox::currentIndexChanged, this, [this, speed] {
        m_player->setOption(QStringLiteral("speed"),
                            QString::number(speed->currentData().toDouble()));
    });
    auto *speedLabel = new QLabel(tr("Speed"), box);
    speedLabel->setBuddy(speed);
    row->addWidget(speedLabel);
    row->addWidget(speed);

    auto *volume = new QSlider(Qt::Horizontal, box);
    volume->setRange(0, 100);
    volume->setValue(100);
    volume->setFixedWidth(90);
    volume->setToolTip(tr("Volume"));
    volume->setAccessibleName(tr("Volume"));
    connect(volume, &QSlider::valueChanged, this, [this](int value) {
        m_player->setOption(QStringLiteral("volume"), QString::number(value));
    });
    row->addWidget(volume);

    auto *clip = new QHBoxLayout;
    layout->addLayout(clip);
    const auto textButton = [&](const QString &text, const QKeySequence &keys, auto slot) {
        auto *b = new QPushButton(text, box);
        b->setAutoDefault(false);
        b->setShortcut(keys);
        b->setToolTip(keys.isEmpty() ? QString() : keys.toString(QKeySequence::NativeText));
        connect(b, &QPushButton::clicked, this, slot);
        clip->addWidget(b);
        return b;
    };
    m_clipButtons << textButton(tr("Clip begins here"), QKeySequence(Qt::CTRL | Qt::Key_B),
                                [this] { setClipEnd(m_clipFrom); })
                  << textButton(tr("Clip ends here"), QKeySequence(Qt::CTRL | Qt::Key_E),
                                [this] { setClipEnd(m_clipTo); });
    m_saveButton = textButton(tr("Save clip…"), QKeySequence(QKeySequence::Save),
                              [this] { onSaveClip(); });
    m_clip = new QLabel(box);
    clip->addWidget(m_clip, 1);
    return box;
}

// ── what there is ───────────────────────────────────────────────────────────

void PlaybackWindow::setCameras(const QList<FootageCamera> &cameras)
{
    const QString chosen = m_camera->currentData().toString();
    // What decides where the footage is looked for.
    const auto place = [this] {
        const FootageCamera c = m_cameras.value(m_camera->currentIndex());
        return QVariantList{c.camera.id, c.camera.host, c.camera.user, c.camera.password,
                            c.camera.passwordCommand, c.camera.passwordSource, c.camera.passwordEpoch,
                            c.camera.https, c.camera.channel, c.archiveDir, c.eventDir, c.eventPrefix};
    };
    const QVariantList before = place();
    m_cameras = cameras;
    {
        const QSignalBlocker quiet(m_camera);
        m_camera->clear();
        for (const FootageCamera &c : cameras)
            m_camera->addItem(c.camera.label(), c.camera.id);
        m_camera->setCurrentIndex(qMax(0, m_camera->findData(chosen)));
    }
    if (m_source && place() != before)
        changeSource();
}

void PlaybackWindow::showCamera(const QString &cameraId, const QDateTime &when)
{
    const int index = m_camera->findData(cameraId);
    if (index >= 0) {
        const QSignalBlocker quiet(m_camera);
        m_camera->setCurrentIndex(index);
    }
    m_day = when.isValid() ? when.date() : QDate::currentDate();
    showDay(m_day);
    changeSource();
    m_playWhenFound = when;
}

void PlaybackWindow::lookIn(int place)
{
    const QSignalBlocker quiet(m_place);
    m_place->setCurrentIndex(place);
}

void PlaybackWindow::showLatest(const QString &cameraId)
{
    lookIn(0);
    showCamera(cameraId);
    m_latest = Latest::Looking;
}

QString PlaybackWindow::cameraId() const
{
    return m_camera->currentData().toString();
}

namespace {

/// Until when an event lasted. One whose end is not known, being under way or
/// cut off, is given a moment.
QDateTime endOf(const QDateTime &time, const QDateTime &end = {})
{
    return end.isValid() ? end : time.addSecs(10);
}

} // namespace

void PlaybackWindow::showEvent(const QString &cameraId, const QDateTime &time)
{
    lookIn(0);
    showCamera(cameraId, time);
    m_playWhenFound = {};
    m_eventAsked = time;
}

QDateTime PlaybackWindow::momentOf(const QDateTime &time, const QDateTime &end) const
{
    // Whoever set it off was there before the camera said so.
    const QDateTime early = qMax(m_day.startOfDay(), time.addSecs(-3));
    const int clip = clipAt(m_clips, early);
    if (clip < 0 || m_clips.at(clip).start >= qMax(end, time.addSecs(1)))
        return {};
    return qMax(early, m_clips.at(clip).start);
}

void PlaybackWindow::playEvent(const QString &error)
{
    const QDateTime time = std::exchange(m_eventAsked, {});
    const QDateTime from = error.isEmpty() ? momentOf(time, endOf(time)) : QDateTime();
    if (from.isValid()) {
        playFrom(from, true);
    } else if (m_place->currentIndex() == 0) {
        lookIn(1);
        changeSource();
        m_eventAsked = time;
    } else if (!error.isEmpty()) {
        say(tr("This computer has no recording of that moment, and the camera's card "
               "cannot be read: %1").arg(error), Tone::Bad);
    } else {
        say(tr("There is no recording of that moment."));
    }
}

void PlaybackWindow::changeSource()
{
    const bool card = m_place->currentIndex() == 1;
    m_stream->setVisible(card);
    m_streamLabel->setVisible(card);
    m_downloadButton->setVisible(card);

    stop();
    // A new one rather than the old one asked anew: answers still under way
    // have nowhere to arrive.
    if (m_source) {
        m_source->disconnect(this);
        m_source->deleteLater();
        m_source = nullptr;
    }
    const int index = m_camera->currentIndex();
    if (index >= 0 && index < m_cameras.size()) {
        const FootageCamera &c = m_cameras.at(index);
        if (card) {
            auto *source = new CardFootage(c.camera, this);
            source->setStream(m_stream->currentData().toString());
            m_source = source;
        } else {
            m_source = new LocalFootage(c.archiveDir, c.eventDir, c.eventPrefix, this);
        }
        connect(m_source, &FootageSource::daysFound, this, &PlaybackWindow::onDaysFound);
        connect(m_source, &FootageSource::clipsFound, this, &PlaybackWindow::onClipsFound);
        connect(m_source, &FootageSource::dayAfterFound, this, &PlaybackWindow::onDayAfterFound);
        connect(m_source, &FootageSource::opened, this, &PlaybackWindow::onOpened);
        connect(m_source, &FootageSource::openFailed, this, &PlaybackWindow::onOpenFailed);
        connect(m_source, &FootageSource::failed, this, &PlaybackWindow::onFailed);
    }
    markDays({});
    m_askDays = true;
    changeDay(m_day);
}

void PlaybackWindow::latestOf(const QList<QDate> &days)
{
    if (m_latest != Latest::Looking)
        return;
    // Not one of a camera whose clock is ahead.
    const auto after = std::upper_bound(days.cbegin(), days.cend(), QDate::currentDate());
    if (after != days.cbegin()) {
        const QDate last = *std::prev(after);
        if (last != m_day) {
            showDay(last);
            changeDay(last);
        }
        // The day's list may have come first, and is what the camera says.
        m_latest = m_listed.isValid() ? Latest::No : Latest::OnTheDay;
        if (m_listed.isValid())
            sayNothingHere();
    } else if (m_place->currentIndex() == 0) {
        lookIn(1);
        changeSource();
        m_latest = Latest::Looking;
    } else {
        m_latest = Latest::Nowhere;
        sayNothingHere();
    }
}

void PlaybackWindow::sayNothingHere()
{
    if (m_latest == Latest::Nowhere)
        say(tr("Nothing was recorded this month or last, on this computer or on the camera's card."));
    else if (m_latest != Latest::Looking)
        say(tr("Nothing was recorded on this day."));
}

void PlaybackWindow::changeStream()
{
    auto *card = qobject_cast<CardFootage *>(m_source);
    if (!card)
        return;
    card->setStream(m_stream->currentData().toString());
    markDays({});
    m_askDays = true;
    changeDay(m_day);
}

void PlaybackWindow::showDay(const QDate &day)
{
    const QSignalBlocker still(m_calendar);
    const int month = m_calendar->monthShown();
    m_calendar->setMaximumDate(QDate::currentDate());
    m_calendar->setSelectedDate(day);
    m_askDays = m_askDays || m_calendar->monthShown() != month;
}

void PlaybackWindow::changeEvent(QEvent *event)
{
    // One left open overnight.
    if (event->type() == QEvent::ActivationChange && isActiveWindow())
        m_calendar->setMaximumDate(QDate::currentDate());
    QDialog::changeEvent(event);
}

void PlaybackWindow::askSoon()
{
    m_settle.start(m_place->currentIndex() == 1 ? 300 : 80);
}

void PlaybackWindow::ask()
{
    if (!m_source)
        return;
    readEvents();
    if (std::exchange(m_askClips, false))
        m_source->findClips(m_day);
    if (std::exchange(m_askDays, false)) {
        const QDate first(m_calendar->yearShown(), m_calendar->monthShown(), 1);
        m_source->findDays(m_latest == Latest::Looking ? first.addMonths(-1) : first,
                           first.addMonths(1).addDays(-1));
    }
}

void PlaybackWindow::onDaysFound(const QList<QDate> &days)
{
    markDays(days);
    latestOf(days);
}

void PlaybackWindow::markDays(const QList<QDate> &days)
{
    m_calendar->setDateTextFormat({}, {});
    // Not by colour alone.
    QTextCharFormat format;
    format.setFontWeight(QFont::Bold);
    format.setFontUnderline(true);
    format.setToolTip(tr("Has recordings"));
    for (const QDate &day : days)
        m_calendar->setDateTextFormat(day, format);
}

void PlaybackWindow::changeDay(const QDate &day)
{
    stop();
    m_playWhenFound = {};
    m_eventAsked = {};
    m_latest = Latest::No;
    m_day = day;
    m_clips.clear();
    m_listed = {};
    m_at = {};
    m_clipFrom = m_clipTo = {};
    showClip();
    m_table->setRowCount(0);
    m_timeline->setDay(day);
    showEvents();
    m_timeline->setEnabled(false);
    m_clock->clear();
    updateButtons();
    if (!m_source)
        return;
    say(tr("Looking for recordings…"));
    m_askClips = true;
    askSoon();
}

void PlaybackWindow::onClipsFound(const QDate &day, const QList<FootageClip> &clips)
{
    if (day != m_day)
        return;
    const bool first = !m_listed.isValid();
    const int row = m_table->currentRow();
    const FootageClip selected = row >= 0 && row < m_clips.size() ? m_clips.at(row) : FootageClip();
    m_listed = QDateTime::currentDateTime();
    m_clips = clips;
    if (const int playing = currentIndex(); playing >= 0)
        m_current = clips.at(playing);   // it may have grown
    m_timeline->setClips(clips);
    m_timeline->setEnabled(!clips.isEmpty());

    int select = 0;
    m_table->setRowCount(int(clips.size()));
    for (int i = 0; i < clips.size(); ++i) {
        const FootageClip &clip = clips.at(i);
        if (selected.isValid() && clip.sameAs(selected))
            select = i;
        const qint64 seconds = clip.start.secsTo(clip.end);
        const QStringList cells{
            clip.start.toString(clip.start.date() == day ? QStringLiteral("HH:mm:ss")
                                                         : QStringLiteral("yyyy-MM-dd HH:mm:ss")),
            QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')),
            clip.size > 0 ? QLocale().formattedDataSize(clip.size) : QStringLiteral("–")};
        for (int column = 0; column < cells.size(); ++column)
            m_table->setItem(i, column, new QTableWidgetItem(cells.at(column)));
    }
    if (!clips.isEmpty())
        m_table->selectRow(select);
    if (first && !clips.isEmpty()) {
        m_at = qMax(clips.first().start, day.startOfDay());
        m_timeline->setTime(m_at);
    }

    showEvents();   // which of them there is footage of
    const QDateTime when = std::exchange(m_playWhenFound, {});
    if (m_goingOn) {
        playNext(true);
    } else if (std::exchange(m_nextEvent, false)) {
        playNextEvent(true);
    } else if (m_onward.isValid() && clipAt(clips, when) < 0) {
        // Only the end of what has played already.
        m_goingOn = true;
        if (day < QDate::currentDate())
            m_source->findDayAfter(day);
        else
            nothingMore();
    } else if (m_eventAsked.isValid()) {
        playEvent();
    } else if (clips.isEmpty()) {
        sayNothingHere();
    } else if (std::exchange(m_latest, Latest::No) != Latest::No) {
        playClip(int(clips.size()) - 1);
        setPaused(!when.isValid());   // unless Play was pressed meanwhile
    } else {
        say(tr("%n recording(s) found.", nullptr, int(clips.size())));
        if (when.isValid())
            playFrom(when, true);
    }
    updateButtons();
}

void PlaybackWindow::onDayAfterFound(const QDate &day)
{
    if (!m_goingOn)
        return;
    if (!day.isValid()) {
        nothingMore();
        return;
    }
    const QDateTime after = m_onward;
    playFrom(qMax(day.startOfDay(), after));
    m_onward = after;
}

void PlaybackWindow::onFailed(const QString &reason)
{
    if (std::exchange(m_goingOn, false) && m_stage == Stage::Ended)
        stop();
    m_onward = {};
    m_nextEvent = false;
    if (m_eventAsked.isValid())
        playEvent(reason);
    else if (std::exchange(m_latest, Latest::No) != Latest::No)
        say(tr("This computer has no recording of this camera, and the camera's card "
               "cannot be read: %1").arg(reason), Tone::Bad);
    else if (!m_status->text().endsWith(reason))   // of the days, after the same of the day
        say(reason, Tone::Bad);
    updateButtons();   // Play asks again
}

void PlaybackWindow::onOpenFailed(const QString &reason)
{
    stop();
    say(reason, Tone::Bad);
}

// ── playing ─────────────────────────────────────────────────────────────────

int PlaybackWindow::currentIndex() const
{
    for (int i = 0; m_current.isValid() && i < m_clips.size(); ++i)
        if (m_clips.at(i).sameAs(m_current))
            return i;
    return -1;
}

bool PlaybackWindow::isStale() const
{
    return !m_listed.isValid() || m_listed < m_day.addDays(1).startOfDay();
}

void PlaybackWindow::playFrom(const QDateTime &when, bool refreshed)
{
    if (when < m_day.startOfDay() || when >= m_day.addDays(1).startOfDay()) {
        const QDateTime then = when;   // may be one that changeDay() clears
        showDay(then.date());
        changeDay(then.date());
        m_playWhenFound = then;
        return;
    }
    const int index = clipAt(m_clips, when);
    if (index >= 0) {
        playClip(index, when);
    } else if (!refreshed && isStale() && m_source) {
        m_playWhenFound = when;
        m_source->findClips(m_day);
    } else {
        if (m_at.isValid())
            m_timeline->setTime(m_at);   // nobody went there
        say(tr("Nothing was recorded after that."));
    }
}

void PlaybackWindow::playClip(int index, const QDateTime &when)
{
    const FootageClip clip = m_clips.at(index);
    // The list goes along with what plays, unless something else was picked in
    // it meanwhile.
    if (m_stage != Stage::Ended || m_table->currentRow() == currentIndex())
        m_table->selectRow(index);
    m_goingOn = false;
    m_onward = {};
    m_nextEvent = false;
    m_playWhenFound = {};
    // One over midnight begins, on the day after, with the day.
    m_from = qMax(clip.start, m_day.startOfDay());
    if (when.isValid())
        m_from = qMax(m_from, when);
    m_at = m_from;
    m_timeline->setTime(m_at);
    nameEvents();
    setPaused(false);

    const bool same = m_current.isValid() && clip.sameAs(m_current);
    if (same && m_stage == Stage::Playing) {
        say({});
        seek();
        return;
    }
    say(tr("Loading…"));
    if (same && (m_stage == Stage::Asked || m_stage == Stage::Opening))
        return;   // m_from is read once it is there
    m_current = clip;
    m_stage = Stage::Asked;
    updateButtons();
    m_source->open(clip);
}

void PlaybackWindow::seek()
{
    m_player->command({QStringLiteral("seek"), QString::number(m_current.start.secsTo(m_from)),
                       QStringLiteral("absolute")});
}

void PlaybackWindow::onOpened(const FootageClip &clip, const QString &address)
{
    if (m_stage != Stage::Asked || !clip.sameAs(m_current))
        return;
    m_stage = Stage::Opening;
    m_begun = m_from;
    m_player->setOption(QStringLiteral("start"),
                        QString::number(m_current.start.secsTo(m_from)));
    m_player->play(address);
}

void PlaybackWindow::onLoaded()
{
    if (m_stage != Stage::Opening)
        return;   // the one before
    m_stage = Stage::Playing;
    say({});
    if (m_from != m_begun)
        seek();
}

void PlaybackWindow::onPosition(double seconds)
{
    if (m_stage != Stage::Playing)
        return;
    m_at = m_current.start.addMSecs(qint64(seconds * 1000));
    const QString clock = QLocale().toString(m_at.time(), QStringLiteral("HH:mm:ss"));
    if (clock == m_clock->text())
        return;
    m_clock->setText(clock);
    m_timeline->setTime(m_at);
    nameEvents();
}

void PlaybackWindow::onEnd(const QString &reason)
{
    if (m_stage != Stage::Opening && m_stage != Stage::Playing)
        return;   // the one before
    if (reason.startsWith(QLatin1String("error"))) {
        stop();
        say(tr("This recording cannot be played: %1").arg(reason), Tone::Bad);
    } else if (reason == QLatin1String("eof")) {
        m_stage = Stage::Ended;
        if (!m_goingOn)
            playNext();
    }
}

void PlaybackWindow::playNext(bool refreshed)
{
    if (!m_current.isValid() || !m_source)
        return;
    int next = currentIndex() + 1;
    if (next == 0)   // it is gone from the list
        while (next < m_clips.size() && m_clips.at(next).start <= m_current.start)
            ++next;
    if (next < m_clips.size()) {
        playClip(next);
        return;
    }
    m_goingOn = true;
    m_onward = m_current.end;
    if (!refreshed && isStale())
        m_source->findClips(m_day);   // it was not over yet
    else if (m_day < QDate::currentDate())
        m_source->findDayAfter(m_day);
    else
        nothingMore();
}

void PlaybackWindow::nothingMore()
{
    m_goingOn = false;
    m_onward = {};
    if (m_stage == Stage::Ended)
        stop();
    say(tr("Nothing was recorded after that."));
}

void PlaybackWindow::playPrevious()
{
    const int index = currentIndex();
    if (index < 0)
        return;
    // From well into one, to its beginning first, as every player does.
    const bool begun = qMax(m_current.start, m_day.startOfDay()).secsTo(m_at) > 3;
    playClip(begun ? index : qMax(0, index - 1));
}

void PlaybackWindow::skip(int seconds)
{
    int index = m_current.isValid() ? currentIndex() : clipAt(m_clips, m_at);
    if (index < 0 && seconds < 0) {
        // From after the last one, back into it; also if what plays is gone
        // from the list.
        while (index + 1 < m_clips.size() && m_clips.at(index + 1).start <= m_at)
            ++index;
    }
    if (index < 0) {
        playFrom(m_at.addSecs(seconds));
        return;
    }
    const QDateTime to = m_at.addSecs(seconds);
    if (seconds < 0) {
        // Over a gap: into the end of what is before it.
        if (to < m_clips.at(index).start && index > 0) {
            --index;
            playClip(index, qMin(to, m_clips.at(index).end.addSecs(seconds)));
        } else {
            playClip(index, to);
        }
        return;
    }
    while (index < m_clips.size() && m_clips.at(index).end <= to)
        ++index;
    if (index < m_clips.size()) {
        playClip(index, to);
        return;
    }
    m_timeline->setTime(m_at);
    if (m_current.isValid() && !isStale())
        playNext();
    else
        playFrom(qMin(to, m_day.addDays(1).startOfDay().addSecs(-1)));
}

void PlaybackWindow::togglePause()
{
    if (m_stage == Stage::Ended) {
        stop();   // there was more to come, which is not wanted
    } else if (m_current.isValid()) {
        setPaused(!m_paused);
    } else if (m_source && isStale()) {
        // Today's list grows while one looks at it.
        m_playWhenFound = m_timeline->time();
        m_source->findClips(m_day);
    } else {
        playFrom(m_timeline->time());
    }
}

// ── what was seen ───────────────────────────────────────────────────────────

namespace {

QDateTime endOf(const EventEntry &event)
{
    return endOf(event.time, event.end);
}

bool shownInPlayback(const EventEntry &event)
{
    // Not what leolink did or failed to do.
    return event.type == QLatin1String("motion") || event.type == QLatin1String("sound");
}

} // namespace

void PlaybackWindow::readEvents()
{
    const QString id = m_camera->currentData().toString();
    if (id.isEmpty() || id == m_eventsOf)
        return;
    m_eventsOf = id;
    m_events.clear();
    const QList<EventEntry> all = m_log->read(id, 0);
    std::copy_if(all.crbegin(), all.crend(), std::back_inserter(m_events), shownInPlayback);
    showEvents();
}

void PlaybackWindow::onEvent(const EventEntry &entry)
{
    if (entry.cameraId != m_eventsOf || !shownInPlayback(entry))
        return;
    const auto known = std::find_if(m_events.begin(), m_events.end(), [&](const EventEntry &e) {
        return !e.id.isEmpty() && e.id == entry.id;
    });
    if (known != m_events.end())
        *known = entry;
    else
        m_events.append(entry);
    if (entry.time < m_day.addDays(1).startOfDay() && endOf(entry) >= m_day.startOfDay())
        showEvents();
}

void PlaybackWindow::showEvents()
{
    const QString sort = m_filter->currentData().toString();
    const QDateTime from = m_day.startOfDay();
    const QDateTime to = m_day.addDays(1).startOfDay();
    m_shown.clear();
    m_moments.clear();
    QList<TimelineMark> marks;
    // Another camera's, until ask() has read this one's.
    const bool here = m_eventsOf == m_camera->currentData().toString();
    for (const EventEntry &event : here ? std::as_const(m_events) : QList<EventEntry>()) {
        const QDateTime end = endOf(event);
        if (!event.is(sort) || event.time >= to || end < from)
            continue;
        QStringList names;
        for (const QString &one : event.sorts())
            names << detectionName(one);
        m_shown.append({event.time.toMSecsSinceEpoch(), end.toMSecsSinceEpoch(), names});
        const QStringList sorts =
            sort.isEmpty() || sort == event.type ? event.sorts() : QStringList{sort};
        for (const QString &one : sorts)
            marks.append({event.time, end, one});

        if (const QDateTime moment = momentOf(event.time, end); moment.isValid())
            m_moments << moment;
    }
    std::sort(m_moments.begin(), m_moments.end());
    m_timeline->setMarks(marks);

    for (int row = 0; row < m_clips.size() && row < m_table->rowCount(); ++row) {
        const QString text = seen(m_clips.at(row).start.toMSecsSinceEpoch(),
                                  m_clips.at(row).end.toMSecsSinceEpoch());
        auto *item = new QTableWidgetItem(text);
        item->setToolTip(text);
        m_table->setItem(row, 3, item);
    }
    for (QToolButton *button : std::as_const(m_eventButtons))
        button->setEnabled(!m_moments.isEmpty() || (!m_shown.isEmpty() && isStale()));
    nameEvents();
}

QString PlaybackWindow::seen(qint64 from, qint64 to) const
{
    QStringList names;
    for (const Seen &event : m_shown)
        if (event.from <= to && event.to >= from)
            for (const QString &name : event.names)
                if (!names.contains(name))
                    names << name;
    return names.join(QStringLiteral(", "));
}

void PlaybackWindow::nameEvents()
{
    const qint64 now = m_at.toMSecsSinceEpoch();
    m_seen->setText(m_current.isValid() ? seen(now, now) : QString());
}

void PlaybackWindow::playNextEvent(bool refreshed)
{
    for (const QDateTime &moment : std::as_const(m_moments)) {
        if (!m_current.isValid() ? moment >= m_at : moment > m_at.addSecs(1)) {
            playFrom(moment);
            return;
        }
    }
    if (!refreshed && isStale() && m_source) {
        m_nextEvent = true;
        m_source->findClips(m_day);
        return;
    }
    say(tr("No later event on this day."));
}

void PlaybackWindow::playPreviousEvent()
{
    for (auto moment = m_moments.crbegin(); moment != m_moments.crend(); ++moment) {
        // From a little into one, to the one before, as with recordings.
        if (*moment < m_at.addSecs(-3)) {
            playFrom(*moment);
            return;
        }
    }
    say(tr("No earlier event on this day."));
}

void PlaybackWindow::setPaused(bool paused)
{
    m_paused = paused;
    m_player->setOption(QStringLiteral("pause"),
                        paused ? QStringLiteral("yes") : QStringLiteral("no"));
    updateButtons();
}

void PlaybackWindow::stop()
{
    m_current = {};
    m_stage = Stage::Idle;
    m_seen->clear();
    m_goingOn = false;
    m_onward = {};
    m_nextEvent = false;
    if (m_source)
        m_source->cancelOpen();
    m_player->stop();
    setPaused(false);
}

void PlaybackWindow::updateButtons()
{
    const bool playing = m_current.isValid() && !m_paused;
    const QString name = playing ? tr("Pause") : tr("Play");
    m_playButton->setIcon(
        style()->standardIcon(playing ? QStyle::SP_MediaPause : QStyle::SP_MediaPlay));
    m_playButton->setToolTip(name);
    m_playButton->setAccessibleName(name);
    m_playButton->setEnabled(m_source && (!m_clips.isEmpty() || isStale()));
    for (QToolButton *button : std::as_const(m_moving))
        button->setEnabled(m_current.isValid());
    const int row = m_table->currentRow();
    m_downloadButton->setEnabled(row >= 0 && row < m_clips.size() && !m_saver->isBusy());
    for (QPushButton *button : std::as_const(m_clipButtons))
        button->setEnabled(m_at.isValid());
    m_saveButton->setEnabled(canSaveClip());
    m_progress->setVisible(m_saver->isBusy());
    m_cancelButton->setVisible(m_saver->isBusy());
}

void PlaybackWindow::say(const QString &text, Tone tone)
{
    m_status->setStyleSheet(tone == Tone::Good   ? QStringLiteral("color:#27ae60;")
                            : tone == Tone::Bad ? QStringLiteral("color:#c0392b;")
                                                : QStringLiteral("color:#7f8c8d;"));
    m_status->setText(text);
}

void PlaybackWindow::done(int result)
{
    m_saver->cancel();
    stop();
    QDialog::done(result);
}

// ── saving ──────────────────────────────────────────────────────────────────

void PlaybackWindow::setClipEnd(QDateTime &end)
{
    end = m_at;
    // The other end no longer fits: it is to be set anew.
    if (m_clipFrom.isValid() && m_clipTo.isValid() && m_clipTo <= m_clipFrom)
        (&end == &m_clipFrom ? m_clipTo : m_clipFrom) = {};
    showClip();
    updateButtons();
}

void PlaybackWindow::showClip()
{
    m_timeline->setSpan(m_clipFrom, m_clipTo);
    const auto clock = [](const QDateTime &when) {
        return when.isValid() ? when.toString(QStringLiteral("HH:mm:ss")) : QStringLiteral("…");
    };
    m_clip->setText(m_clipFrom.isValid() || m_clipTo.isValid()
                        ? QStringLiteral("%1 – %2").arg(clock(m_clipFrom), clock(m_clipTo))
                        : QString());
}

bool PlaybackWindow::canSaveClip() const
{
    return m_clipFrom.isValid() && m_clipTo.isValid() && m_source && !m_saver->isBusy();
}

PlaybackWindow::Saving PlaybackWindow::downloading()
{
    auto *card = qobject_cast<CardFootage *>(m_source);
    const int row = m_table->currentRow();
    if (!card || row < 0 || row >= m_clips.size())
        return {};
    return [this, client = card->client(), clip = m_clips.at(row)](const QString &target) {
        m_saver->download(client, clip, target);
    };
}

PlaybackWindow::Saving PlaybackWindow::savingClip()
{
    if (!canSaveClip())
        return {};
    auto *card = qobject_cast<CardFootage *>(m_source);
    return [this, client = card ? card->client() : nullptr, clips = m_clips, from = m_clipFrom,
            to = m_clipTo](const QString &target) {
        m_saver->save(client, clips, from, to, target);
    };
}

void PlaybackWindow::askWhere(const Saving &saving, const QString &title, const QString &suggested,
                              const QString &filter)
{
    const QString target = QFileDialog::getSaveFileName(
        this, title,
        QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + QLatin1Char('/') +
            suggested,
        filter);
    if (!target.isEmpty())
        save(saving, target);
}

void PlaybackWindow::save(const Saving &saving, const QString &target)
{
    if (!saving)
        return;
    say(tr("Saving…"));
    saving(target);
    updateButtons();
}

void PlaybackWindow::downloadTo(const QString &target)
{
    save(downloading(), target);
}

void PlaybackWindow::saveClipTo(const QString &target)
{
    save(savingClip(), target);
}

void PlaybackWindow::onDownload()
{
    if (const Saving saving = downloading())
        askWhere(saving, tr("Save recording"),
                 QFileInfo(m_clips.at(m_table->currentRow()).recording.name).fileName(), {});
}

void PlaybackWindow::onSaveClip()
{
    const Saving saving = savingClip();
    if (!saving)
        return;
    // Named for the camera and the moment, as recordings are.
    QString camera = m_camera->currentText();
    camera.replace(QRegularExpression(QStringLiteral("[^\\w-]+"),
                                      QRegularExpression::UseUnicodePropertiesOption),
                   QStringLiteral("_"));
    askWhere(saving, tr("Save clip"),
             QStringLiteral("%1-%2.mkv").arg(camera, m_clipFrom.toString(kRecordingStamp)),
             tr("Videos (*.mkv *.mp4)"));
}

void PlaybackWindow::onSaved(const QString &target, const QString &error)
{
    updateButtons();
    if (error.isEmpty())
        say(tr("Saved to %1").arg(target), Tone::Good);
    else
        say(tr("Not saved: %1").arg(error), Tone::Bad);
}

} // namespace leolink
