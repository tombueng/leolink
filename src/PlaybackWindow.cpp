#include "PlaybackWindow.h"

#include <utility>

#include <QAction>
#include <QCalendarWidget>
#include <QComboBox>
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

#include "HttpApiLink.h"
#include "MpvWidget.h"
#include "Timeline.h"

namespace leolink {

PlaybackWindow::PlaybackWindow(const QList<FootageCamera> &cameras, const QString &hwdec,
                               QWidget *parent)
    : QDialog(parent), m_cameras(cameras), m_day(QDate::currentDate())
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
    for (const FootageCamera &c : std::as_const(m_cameras))
        m_camera->addItem(c.camera.label(), c.camera.id);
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
    layout->addLayout(choices);
    for (QComboBox *choice : {m_camera, m_place, m_stream})
        connect(choice, &QComboBox::currentIndexChanged, this, &PlaybackWindow::changeSource);

    m_calendar = new QCalendarWidget(box);
    m_calendar->setMaximumDate(QDate::currentDate());
    m_calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    layout->addWidget(m_calendar);
    connect(m_calendar, &QCalendarWidget::selectionChanged, this,
            [this] { changeDay(m_calendar->selectedDate()); });
    connect(m_calendar, &QCalendarWidget::currentPageChanged, this, &PlaybackWindow::findDays);

    m_table = new QTableWidget(box);
    m_table->setTabKeyNavigation(false);   // Tab goes on to the next widget, not the next cell
    m_table->setColumnCount(3);
    m_table->setHorizontalHeaderLabels({tr("Start"), tr("Length"), tr("Size")});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    layout->addWidget(m_table, 1);
    connect(m_table, &QTableWidget::itemSelectionChanged, this, &PlaybackWindow::updateButtons);
    // Double click, or Enter.
    connect(m_table, &QTableWidget::cellActivated, this, [this](int row, int) {
        if (row < m_clips.size())
            playClip(row);
    });

    m_downloadButton = new QPushButton(tr("Download…"), box);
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
    connect(m_player, &MpvWidget::fileLoaded, this, [this] {
        m_loading = false;
        say({});
    });
    connect(m_player, &MpvWidget::positionChanged, this, &PlaybackWindow::onPosition);
    connect(m_player, &MpvWidget::endOfFile, this, &PlaybackWindow::onEnd);

    m_timeline = new Timeline(box);
    layout->addWidget(m_timeline);
    connect(m_timeline, &Timeline::picked, this, &PlaybackWindow::playFrom);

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
             << button(QStyle::SP_MediaSkipForward, tr("Next recording"), [this] {
                    if (!playNext())
                        say(tr("Nothing was recorded after that."));
                });

    m_clock = new QLabel(box);
    row->addSpacing(8);
    row->addWidget(m_clock);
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

void PlaybackWindow::showCamera(const QString &cameraId, const QDateTime &when)
{
    const int index = m_camera->findData(cameraId);
    {
        const QSignalBlocker quiet(m_camera);
        const QSignalBlocker still(m_calendar);
        if (index >= 0)
            m_camera->setCurrentIndex(index);
        m_day = when.isValid() ? when.date() : QDate::currentDate();
        m_calendar->setMaximumDate(QDate::currentDate());
        m_calendar->setSelectedDate(m_day);
    }
    changeSource();
    m_playWhenFound = when;
}

void PlaybackWindow::changeSource()
{
    stop();
    m_playWhenFound = {};
    const bool card = m_place->currentIndex() == 1;
    m_stream->setVisible(card);
    m_streamLabel->setVisible(card);
    m_downloadButton->setVisible(card);

    // A new one rather than the old one asked anew: answers still under way
    // have nowhere to arrive.
    if (m_source) {
        m_source->disconnect(this);
        m_source->deleteLater();
        m_source = nullptr;
    }
    const int index = m_camera->currentIndex();
    if (index < 0 || index >= m_cameras.size())
        return;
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
    connect(m_source, &FootageSource::opened, this, &PlaybackWindow::onOpened);
    connect(m_source, &FootageSource::failed, this, &PlaybackWindow::onFailed);
    onDaysFound({});
    findDays();
    changeDay(m_day);
}

void PlaybackWindow::findDays()
{
    if (!m_source)
        return;
    const QDate first(m_calendar->yearShown(), m_calendar->monthShown(), 1);
    m_source->findDays(first, first.addMonths(1).addDays(-1));
}

void PlaybackWindow::onDaysFound(const QList<QDate> &days)
{
    m_calendar->setDateTextFormat({}, {});
    m_days = days;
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
    m_table->setRowCount(0);
    m_timeline->setDay(day);
    m_timeline->setEnabled(false);
    m_clock->clear();
    updateButtons();
    if (!m_source)
        return;
    say(tr("Looking for recordings…"));
    m_source->findClips(day);
}

void PlaybackWindow::onClipsFound(const QDate &day, const QList<FootageClip> &clips)
{
    if (day != m_day)
        return;
    m_clips = clips;
    m_timeline->setClips(clips);
    m_timeline->setEnabled(!clips.isEmpty());

    m_table->setRowCount(int(clips.size()));
    for (int row = 0; row < clips.size(); ++row) {
        const FootageClip &clip = clips.at(row);
        const qint64 seconds = clip.start.secsTo(clip.end);
        const QStringList cells{
            clip.start.toString(clip.start.date() == day ? QStringLiteral("HH:mm:ss")
                                                         : QStringLiteral("yyyy-MM-dd HH:mm:ss")),
            QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0')),
            clip.size > 0 ? QLocale().formattedDataSize(clip.size) : QStringLiteral("–")};
        for (int column = 0; column < cells.size(); ++column)
            m_table->setItem(row, column, new QTableWidgetItem(cells.at(column)));
    }

    const QDateTime when = std::exchange(m_playWhenFound, {});
    if (clips.isEmpty()) {
        say(tr("Nothing was recorded on this day."));
    } else {
        say(tr("%n recording(s) found.", nullptr, int(clips.size())));
        m_table->selectRow(0);
        m_timeline->setTime(clips.first().start);
        if (when.isValid())
            playFrom(when);
    }
    updateButtons();
}

void PlaybackWindow::onFailed(const QString &reason)
{
    if (m_loading)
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

void PlaybackWindow::playClip(int index)
{
    // One over midnight begins, on the day after, with the day.
    playFrom(qMax(m_clips.at(index).start, m_day.startOfDay()));
}

void PlaybackWindow::playFrom(QDateTime when)
{
    if (when < m_day.startOfDay() || when >= m_day.addDays(1).startOfDay()) {
        const QSignalBlocker still(m_calendar);
        m_calendar->setSelectedDate(when.date());
        changeDay(when.date());
        findDays();
        m_playWhenFound = when;
        return;
    }
    const int index = clipAt(m_clips, when);
    if (index < 0 || !m_source) {
        say(tr("Nothing was recorded after that."));
        return;
    }
    const FootageClip &clip = m_clips.at(index);
    m_from = qMax(when, clip.start);
    m_timeline->setTime(m_from);
    m_table->selectRow(index);
    setPaused(false);
    say({});
    if (!m_loading && m_current.isValid() && clip.sameAs(m_current)) {
        m_player->command({QStringLiteral("seek"),
                           QString::number(double(clip.start.secsTo(m_from))),
                           QStringLiteral("absolute")});
        return;
    }
    const bool asked = m_loading && clip.sameAs(m_current);
    m_current = clip;
    m_loading = true;
    updateButtons();
    say(tr("Loading…"));
    if (!asked)   // and if it was, m_from is read once it is there
        m_source->open(clip);
}

void PlaybackWindow::onOpened(const FootageClip &clip, const QString &address)
{
    if (!m_loading || !clip.sameAs(m_current))
        return;
    m_player->setOption(QStringLiteral("start"),
                        QString::number(m_current.start.secsTo(m_from)));
    m_player->play(address);
}

void PlaybackWindow::onPosition(double seconds)
{
    if (m_loading || !m_current.isValid())
        return;   // the one before, still
    const QDateTime now = m_current.start.addMSecs(qint64(seconds * 1000));
    const QString clock = QLocale().toString(now.time(), QStringLiteral("HH:mm:ss"));
    if (clock == m_clock->text())
        return;
    m_clock->setText(clock);
    m_timeline->setTime(now);
}

void PlaybackWindow::onEnd(const QString &reason)
{
    if (reason.startsWith(QLatin1String("error"))) {
        stop();
        say(tr("This recording cannot be played: %1").arg(reason), Tone::Bad);
        return;
    }
    if (reason != QLatin1String("eof") || m_loading)
        return;   // stopped, or another one is on its way
    if (!playNext()) {
        stop();
        say(tr("Nothing was recorded after that."));
    }
}

bool PlaybackWindow::playNext()
{
    const int index = currentIndex();
    if (index < 0)
        return false;
    if (index + 1 < m_clips.size()) {
        playClip(index + 1);
        return true;
    }
    // On to the next day that has something, as far as the calendar shows.
    for (const QDate &day : std::as_const(m_days)) {
        if (day > m_day) {
            playFrom(qMax(day.startOfDay(), m_current.end));
            return true;
        }
    }
    // The last of the month: the next one is not known yet.
    const QDate next = m_day.addDays(1);
    if (next.day() == 1 && next <= QDate::currentDate()) {
        playFrom(qMax(next.startOfDay(), m_current.end));
        return true;
    }
    return false;
}

void PlaybackWindow::playPrevious()
{
    const int index = currentIndex();
    if (index < 0)
        return;
    // From well into one, to its beginning first, as every player does.
    const bool begun = m_current.start.secsTo(m_timeline->time()) > 3;
    playClip(begun ? index : qMax(0, index - 1));
}

void PlaybackWindow::skip(int seconds)
{
    const int index = currentIndex();
    if (index < 0)
        return;
    QDateTime to = m_timeline->time().addSecs(seconds);
    // Back over a gap: into the end of what is before it.
    if (seconds < 0 && to < m_current.start) {
        to = m_current.start;
        if (index > 0)
            to = qMax(m_clips.at(index - 1).start, m_clips.at(index - 1).end.addSecs(seconds));
    }
    playFrom(qMax(to, m_day.startOfDay()));
}

void PlaybackWindow::togglePause()
{
    if (m_current.isValid()) {
        setPaused(!m_paused);
    } else if (m_source && m_day == QDate::currentDate()) {
        // Today's list grows while one looks at it.
        const QDateTime when = m_timeline->time();
        m_source->findClips(m_day);
        m_playWhenFound = when;
    } else {
        playFrom(m_timeline->time());
    }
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
    m_loading = false;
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
    // The download is this client's, and must not end with another choice of
    // camera; the choices wait for it instead.
    for (QComboBox *choice : {m_camera, m_place, m_stream})
        choice->setEnabled(false);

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

    m_progress->hide();
    for (QComboBox *choice : {m_camera, m_place, m_stream})
        choice->setEnabled(true);
    updateButtons();
    if (error.isEmpty())
        say(tr("Saved to %1").arg(target), Tone::Good);
    else
        say(tr("Download failed: %1").arg(error), Tone::Bad);
}

void PlaybackWindow::cancelDownload()
{
    if (QNetworkReply *reply = std::exchange(m_download, nullptr)) {
        QObject::disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
    if (m_target) {
        m_target->cancelWriting();   // its temporary file goes with it
        delete std::exchange(m_target, nullptr);
    }
}

} // namespace leolink
