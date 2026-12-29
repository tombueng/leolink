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
#include <QNetworkReply>
#include <QProgressBar>
#include <QPushButton>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QStandardPaths>
#include <QStyle>
#include <QTableWidget>
#include <QTextCharFormat>
#include <QToolButton>
#include <QVBoxLayout>

#include "DetectionKind.h"
#include "HttpApiLink.h"
#include "MpvWidget.h"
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
    layout->addWidget(m_status);
    m_settle.setSingleShot(true);
    connect(m_log, &EventLog::appended, this, &PlaybackWindow::onEvent);
    connect(m_log, &EventLog::updated, this, &PlaybackWindow::onEvent);
    connect(&m_settle, &QTimer::timeout, this, &PlaybackWindow::ask);
    setCameras(cameras);
    updateButtons();
}

PlaybackWindow::~PlaybackWindow()
{
    cancelDownload();
}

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
    m_progress = new QProgressBar(box);
    m_progress->hide();
    layout->addWidget(m_downloadButton);
    layout->addWidget(m_progress);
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
    return box;
}

// ── what there is ───────────────────────────────────────────────────────────

void PlaybackWindow::setCameras(const QList<FootageCamera> &cameras)
{
    const QString chosen = m_camera->currentData().toString();
    m_cameras = cameras;
    {
        const QSignalBlocker quiet(m_camera);
        m_camera->clear();
        for (const FootageCamera &c : cameras)
            m_camera->addItem(c.camera.label(), c.camera.id);
        m_camera->setCurrentIndex(qMax(0, m_camera->findData(chosen)));
    }
    if (m_source && m_camera->currentData().toString() != chosen)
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
        if (m_source != m_downloadSource)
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
    readEvents();
    onDaysFound({});
    m_askDays = true;
    changeDay(m_day);
}

void PlaybackWindow::changeStream()
{
    auto *card = qobject_cast<CardFootage *>(m_source);
    if (!card)
        return;
    card->setStream(m_stream->currentData().toString());
    onDaysFound({});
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
    m_settle.start(m_place->currentIndex() == 1 ? 300 : 0);
}

void PlaybackWindow::ask()
{
    if (!m_source)
        return;
    if (std::exchange(m_askClips, false))
        m_source->findClips(m_day);
    if (std::exchange(m_askDays, false)) {
        const QDate first(m_calendar->yearShown(), m_calendar->monthShown(), 1);
        m_source->findDays(first, first.addMonths(1).addDays(-1));
    }
}

void PlaybackWindow::onDaysFound(const QList<QDate> &days)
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
    m_day = day;
    m_clips.clear();
    m_listed = {};
    m_at = {};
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
    } else if (clips.isEmpty()) {
        say(tr("Nothing was recorded on this day."));
    } else {
        say(tr("%n recording(s) found.", nullptr, int(clips.size())));
        if (when.isValid())
            playFrom(when);
    }
    updateButtons();
}

void PlaybackWindow::onDayAfterFound(const QDate &day)
{
    if (!m_goingOn)
        return;
    if (day.isValid())
        playFrom(qMax(day.startOfDay(), m_current.end));
    else
        nothingMore();
}

void PlaybackWindow::onFailed(const QString &reason)
{
    if (std::exchange(m_goingOn, false) && m_stage == Stage::Ended)
        stop();
    say(reason, Tone::Bad);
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

void PlaybackWindow::playFrom(const QDateTime &when)
{
    if (when < m_day.startOfDay() || when >= m_day.addDays(1).startOfDay()) {
        const QDateTime then = when;   // may be one that changeDay() clears
        showDay(then.date());
        changeDay(then.date());
        m_playWhenFound = then;
        return;
    }
    const int index = clipAt(m_clips, when);
    if (index < 0)
        say(tr("Nothing was recorded after that."));
    else
        playClip(index, when);
}

void PlaybackWindow::playClip(int index, const QDateTime &when)
{
    const FootageClip clip = m_clips.at(index);
    // The list goes along with what plays, unless something else was picked in
    // it meanwhile.
    if (m_stage != Stage::Ended || m_table->currentRow() == currentIndex())
        m_table->selectRow(index);
    m_goingOn = false;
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
    if (!refreshed && m_listed < m_day.addDays(1).startOfDay())
        m_source->findClips(m_day);   // it was not over yet
    else if (m_day < QDate::currentDate())
        m_source->findDayAfter(m_day);
    else
        nothingMore();
}

void PlaybackWindow::nothingMore()
{
    m_goingOn = false;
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
    if (index < 0)
        return;
    const QDateTime to = m_at.addSecs(seconds);
    if (seconds < 0) {
        // Over a gap: into the end of what is before it.
        if (to < m_clips.at(index).start && index > 0) {
            --index;
            playClip(index, m_clips.at(index).end.addSecs(seconds));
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
    if (m_current.isValid())
        playNext();
    else
        nothingMore();
}

void PlaybackWindow::togglePause()
{
    if (m_stage == Stage::Ended) {
        stop();   // there was more to come, which is not wanted
    } else if (m_current.isValid()) {
        setPaused(!m_paused);
    } else if (m_source && m_day == QDate::currentDate()) {
        // Today's list grows while one looks at it.
        m_playWhenFound = m_timeline->time();
        m_source->findClips(m_day);
    } else {
        playFrom(m_timeline->time());
    }
}

// ── what was seen ───────────────────────────────────────────────────────────

namespace {

/// Until when an event lasted. One whose end is not known, being under way or
/// cut off, is given a moment.
QDateTime endOf(const EventEntry &event)
{
    return event.end.isValid() ? event.end : event.time.addSecs(10);
}

bool shownInPlayback(const EventEntry &event)
{
    // Not what leolink did or failed to do.
    return event.type == QLatin1String("motion") || event.type == QLatin1String("sound");
}

} // namespace

void PlaybackWindow::readEvents()
{
    m_events.clear();
    const QString id = m_camera->currentData().toString();
    if (id.isEmpty())
        return;
    const QList<EventEntry> all = m_log->read(id, 0);
    std::copy_if(all.crbegin(), all.crend(), std::back_inserter(m_events), shownInPlayback);
}

void PlaybackWindow::onEvent(const EventEntry &entry)
{
    if (entry.cameraId != m_camera->currentData().toString() || !shownInPlayback(entry))
        return;
    const auto known = std::find_if(m_events.begin(), m_events.end(), [&](const EventEntry &e) {
        return !e.id.isEmpty() && e.id == entry.id;
    });
    if (known != m_events.end())
        *known = entry;
    else
        m_events.append(entry);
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
    for (const EventEntry &event : std::as_const(m_events)) {
        const QDateTime end = endOf(event);
        if (!event.is(sort) || event.time >= to || end < from)
            continue;
        m_shown << event;
        const QStringList sorts =
            sort.isEmpty() || sort == event.type ? event.sorts() : QStringList{sort};
        for (const QString &one : sorts)
            marks.append({event.time, end, one});

        // Whoever set it off was there before the camera said so.
        const QDateTime early = qMax(from, event.time.addSecs(-3));
        const int clip = clipAt(m_clips, early);
        if (clip >= 0 && m_clips.at(clip).start < qMax(end, event.time.addSecs(1)))
            m_moments << qMax(early, m_clips.at(clip).start);
    }
    std::sort(m_moments.begin(), m_moments.end());
    m_timeline->setMarks(marks);

    for (int row = 0; row < m_clips.size() && row < m_table->rowCount(); ++row) {
        const QString text = seen(m_clips.at(row).start, m_clips.at(row).end);
        auto *item = new QTableWidgetItem(text);
        item->setToolTip(text);
        m_table->setItem(row, 3, item);
    }
    for (QToolButton *button : std::as_const(m_eventButtons))
        button->setEnabled(!m_moments.isEmpty());
    nameEvents();
}

QString PlaybackWindow::seen(const QDateTime &from, const QDateTime &to) const
{
    QStringList names;
    for (const EventEntry &event : m_shown)
        if (event.time <= to && endOf(event) >= from)
            for (const QString &sort : event.sorts())
                if (const QString name = detectionName(sort); !names.contains(name))
                    names << name;
    return names.join(QStringLiteral(", "));
}

void PlaybackWindow::nameEvents()
{
    m_seen->setText(m_current.isValid() ? seen(m_at, m_at) : QString());
}

void PlaybackWindow::playNextEvent()
{
    for (const QDateTime &moment : std::as_const(m_moments)) {
        if (!m_current.isValid() ? moment >= m_at : moment > m_at.addSecs(1)) {
            playFrom(moment);
            return;
        }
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
    m_playButton->setEnabled(!m_clips.isEmpty());
    for (QToolButton *button : std::as_const(m_moving))
        button->setEnabled(m_current.isValid());
    const int row = m_table->currentRow();
    m_downloadButton->setEnabled(row >= 0 && row < m_clips.size() && !m_target);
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
    // Closing ends a download too: leaving the half-written file behind, under
    // a name that looks like the recording, is worse than making the person
    // ask again.
    cancelDownload();
    stop();
    QDialog::done(result);
}

// ── fetching one from the card ──────────────────────────────────────────────

void PlaybackWindow::onDownload()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_clips.size() || m_target)
        return;
    const Recording recording = m_clips.at(row).recording;
    const QString target = QFileDialog::getSaveFileName(
        this, tr("Save recording"),
        QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + QLatin1Char('/') +
            QFileInfo(recording.name).fileName());
    if (!target.isEmpty())
        downloadTo(recording, target);
}

void PlaybackWindow::downloadTo(const Recording &recording, const QString &target)
{
    auto *card = qobject_cast<CardFootage *>(m_source);
    if (m_target || !card)
        return;

    m_target = new QSaveFile(target, this);
    if (!m_target->open(QIODevice::WriteOnly)) {
        delete std::exchange(m_target, nullptr);
        say(tr("Cannot write to %1.").arg(target), Tone::Bad);
        return;
    }
    updateButtons();
    m_progress->setMaximum(0);   // until the camera has said how long it is
    m_progress->show();
    m_downloadSource = card;

    // Gone, or another, once this download was cancelled.
    const QPointer<QSaveFile> file = m_target;
    card->client()->download(recording, [this, file](QNetworkReply *reply, int,
                                                     const QString &error) {
        if (!file) {
            if (reply) {
                reply->abort();
                reply->deleteLater();
            }
            return;
        }
        if (!reply) {
            finishDownload(error);
            return;
        }
        m_download = reply;
        connect(reply, &QNetworkReply::downloadProgress, this,
                [this](qint64 received, qint64 total) {
                    if (total > 0) {
                        m_progress->setMaximum(100);
                        m_progress->setValue(int(received * 100 / total));
                    }
                });
        HttpApiLink::save(reply, m_target, this, [this](const QString &why) {
            m_download = nullptr;
            finishDownload(why);
        });
    });
}

void PlaybackWindow::finishDownload(QString error)
{
    const QString target = m_target->fileName();
    if (!error.isEmpty())
        m_target->cancelWriting();
    else if (!m_target->commit())
        error = tr("Cannot save to %1: %2").arg(target, m_target->errorString());
    delete std::exchange(m_target, nullptr);

    dropDownloadSource();
    m_progress->hide();
    updateButtons();
    if (error.isEmpty())
        say(tr("Saved to %1").arg(target), Tone::Good);
    else
        say(tr("Download failed: %1").arg(error), Tone::Bad);
}

void PlaybackWindow::dropDownloadSource()
{
    if (m_downloadSource && m_downloadSource != m_source)
        m_downloadSource->deleteLater();
    m_downloadSource = nullptr;
}

void PlaybackWindow::cancelDownload()
{
    if (QNetworkReply *reply = m_download) {
        m_download = nullptr;
        QObject::disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
    if (m_target) {
        m_target->cancelWriting();   // its temporary file goes with it
        delete std::exchange(m_target, nullptr);
    }
    dropDownloadSource();
}

} // namespace leolink
