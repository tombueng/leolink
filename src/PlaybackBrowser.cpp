#include "PlaybackBrowser.h"

#include "HttpApiLink.h"

#include <utility>

#include <QComboBox>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QFile>
#include <QSaveFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QNetworkReply>
#include <QPointer>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTableWidget>
#include <QVBoxLayout>

namespace leolink {

PlaybackBrowser::PlaybackBrowser(const CameraConfig &camera, QWidget *parent)
    : QDialog(parent), m_camera(camera), m_client(new ReolinkClient(this))
{
    setWindowTitle(tr("%1 — recordings on the camera").arg(camera.label()));
    resize(860, 560);

    // ── search controls ─────────────────────────────────────────────────────
    m_from = new QDateEdit(QDate::currentDate().addDays(-1), this);
    m_from->setCalendarPopup(true);
    m_to = new QDateEdit(QDate::currentDate(), this);
    m_to->setCalendarPopup(true);

    m_streamType = new QComboBox(this);
    m_streamType->addItem(tr("Main stream"), QStringLiteral("main"));
    m_streamType->addItem(tr("Sub stream"), QStringLiteral("sub"));

    m_searchButton = new QPushButton(tr("Search"), this);
    connect(m_searchButton, &QPushButton::clicked, this, &PlaybackBrowser::onSearch);

    auto *controls = new QHBoxLayout;
    controls->addWidget(new QLabel(tr("From"), this));
    controls->addWidget(m_from);
    controls->addWidget(new QLabel(tr("to"), this));
    controls->addWidget(m_to);
    controls->addSpacing(12);
    controls->addWidget(m_streamType);
    controls->addStretch(1);
    controls->addWidget(m_searchButton);

    // ── results ─────────────────────────────────────────────────────────────
    m_table = new QTableWidget(this);
    m_table->setTabKeyNavigation(false);   // Tab goes on to the next widget, not the next cell
    m_table->setColumnCount(4);
    m_table->setHorizontalHeaderLabels(
        {tr("Start"), tr("Length"), tr("Size"), tr("File")});
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->setVisible(false);
    m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    connect(m_table, &QTableWidget::itemSelectionChanged,
            this, &PlaybackBrowser::onSelectionChanged);
    connect(m_table, &QTableWidget::cellDoubleClicked, this,
            [this](int, int) { onPlay(); });

    m_playButton = new QPushButton(tr("Play"), this);
    m_downloadButton = new QPushButton(tr("Download…"), this);
    m_playButton->setEnabled(false);
    m_downloadButton->setEnabled(false);
    connect(m_playButton, &QPushButton::clicked, this, &PlaybackBrowser::onPlay);
    connect(m_downloadButton, &QPushButton::clicked,
            this, &PlaybackBrowser::onDownload);

    m_progress = new QProgressBar(this);
    m_progress->setVisible(false);

    m_status = new QLabel(
        tr("Pick a period and press Search. Recordings only exist if the "
           "camera has an SD card fitted."),
        this);
    m_status->setWordWrap(true);
    m_status->setStyleSheet(QStringLiteral("color:#7f8c8d;"));

    auto *actions = new QHBoxLayout;
    actions->addWidget(m_playButton);
    actions->addWidget(m_downloadButton);
    actions->addWidget(m_progress, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(controls);
    layout->addWidget(m_table, 1);
    layout->addLayout(actions);
    layout->addWidget(m_status);
    layout->addWidget(buttons);

    connect(m_client, &ReolinkClient::recordingsReady,
            this, &PlaybackBrowser::onRecordingsReady);
    connect(m_client, &ReolinkClient::playbackUrlReady, this, &PlaybackBrowser::play);
    connect(m_client, &ReolinkClient::failed, this, &PlaybackBrowser::onFailed);
    m_client->setCamera(camera);
}

PlaybackBrowser::~PlaybackBrowser()
{
    cancelDownload();
}

void PlaybackBrowser::reject()
{
    // Closing the dialog ends a download too: leaving the half-written file
    // behind, under a name that looks like the recording, is worse than
    // making the person ask again.
    cancelDownload();
    QDialog::reject();
}

void PlaybackBrowser::cancelDownload()
{
    if (QNetworkReply *reply = std::exchange(m_download, nullptr)) {
        QObject::disconnect(reply, nullptr, this, nullptr);
        reply->abort();
        reply->deleteLater();
    }
    if (m_target) {
        m_target->cancelWriting();   // its temporary file goes with it
        delete m_target;
        m_target = nullptr;
    }
}

void PlaybackBrowser::setAsking(bool asking)
{
    m_asking = asking;
    m_searchButton->setEnabled(!asking);
    onSelectionChanged();
    if (asking) {
        m_status->setStyleSheet(QStringLiteral("color:#7f8c8d;"));
        m_status->setText(tr("Asking %1…").arg(m_camera.host));
    }
}

void PlaybackBrowser::onSearch()
{
    setAsking(true);
    m_table->setRowCount(0);
    m_recordings.clear();

    // Whole days: a recording that started before midnight should still turn
    // up when someone searches "yesterday".
    const QDateTime from(m_from->date(), QTime(0, 0, 0));
    const QDateTime to(m_to->date(), QTime(23, 59, 59));
    m_client->searchRecordings(from, to, m_streamType->currentData().toString());
}

void PlaybackBrowser::onRecordingsReady(const QList<Recording> &recordings)
{
    setAsking(false);
    m_recordings = recordings;
    m_table->setRowCount(recordings.size());

    for (int row = 0; row < recordings.size(); ++row) {
        const Recording &r = recordings.at(row);
        m_table->setItem(row, 0, new QTableWidgetItem(
                                     r.start.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));

        const qint64 seconds = r.durationSeconds();
        m_table->setItem(row, 1, new QTableWidgetItem(
                                     seconds > 0
                                         ? QStringLiteral("%1:%2")
                                               .arg(seconds / 60)
                                               .arg(seconds % 60, 2, 10, QLatin1Char('0'))
                                         : QStringLiteral("–")));

        m_table->setItem(row, 2, new QTableWidgetItem(
                                     r.size > 0
                                         ? QLocale().formattedDataSize(r.size)
                                         : QStringLiteral("–")));
        m_table->setItem(row, 3, new QTableWidgetItem(r.name));
    }

    if (recordings.isEmpty()) {
        m_status->setText(
            tr("Nothing found in that period. Either nothing was recorded, or "
               "the camera has no SD card."));
    } else {
        m_status->setText(tr("%n recording(s) found.", nullptr, recordings.size()));
        m_table->selectRow(0);
    }
}

void PlaybackBrowser::onFailed(const QString &reason)
{
    setAsking(false);
    m_status->setStyleSheet(QStringLiteral("color:#c0392b;"));
    m_status->setText(reason);
}

void PlaybackBrowser::onSelectionChanged()
{
    const bool has = m_table->currentRow() >= 0 &&
                     m_table->currentRow() < m_recordings.size();
    m_playButton->setEnabled(has && !m_asking);
    m_downloadButton->setEnabled(has && !m_target);
}

void PlaybackBrowser::onPlay()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_recordings.size() || m_asking)
        return;

    setAsking(true);   // until the camera has said where it is
    m_client->findPlaybackUrl(m_recordings.at(row));
}

void PlaybackBrowser::play(const QUrl &url)
{
    setAsking(false);
    m_status->clear();

    // Handed to an external player rather than shown in a tile: a recording is
    // a file with a timeline, and a viewer built for live pictures has no
    // scrubbing, no pause and no seeking to offer it.
    const QString player = QStandardPaths::findExecutable(QStringLiteral("mpv"));
    if (player.isEmpty()) {
        QMessageBox::information(
            this, tr("No player"),
            tr("mpv was not found. The recording is at:\n\n%1")
                .arg(url.toString()));
        return;
    }
    // The address holds the session token, so mpv reads it from its stdin and
    // not from its command line. The file is owner-only and gone once mpv has
    // it open.
    QTemporaryFile list(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) +
                        QStringLiteral("/leolink-play-XXXXXX"));
    if (!list.open() || list.write(url.toEncoded() + '\n') < 0 || !list.flush()) {
        m_status->setText(tr("No player"));
        return;
    }
    QProcess mpv;
    mpv.setProgram(player);
    // No yt-dlp: a failed load would put the address on its command line. No
    // output: mpv prints the address it cannot open, into leolink's journal.
    mpv.setArguments({QStringLiteral("--ytdl=no"), QStringLiteral("--playlist=-")});
    mpv.setStandardOutputFile(QProcess::nullDevice());
    mpv.setStandardErrorFile(QProcess::nullDevice());
    mpv.setStandardInputFile(list.fileName());
    if (!mpv.startDetached())
        m_status->setText(tr("No player"));
}

void PlaybackBrowser::onDownload()
{
    const int row = m_table->currentRow();
    if (row < 0 || row >= m_recordings.size() || m_target)
        return;

    const Recording &recording = m_recordings.at(row);
    const QString suggested =
        QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) +
        QLatin1Char('/') + QFileInfo(recording.name).fileName();

    const QString target = QFileDialog::getSaveFileName(
        this, tr("Save recording"), suggested);
    if (target.isEmpty())
        return;

    downloadTo(recording, target);
}

void PlaybackBrowser::downloadTo(const Recording &recording, const QString &target)
{
    if (m_target)
        return;

    // Written beside the chosen name and put in its place only once it has
    // all arrived: a download that is cut short must not leave a file that
    // looks like the recording, nor cost the file already under that name.
    m_target = new QSaveFile(target, this);
    if (!m_target->open(QIODevice::WriteOnly)) {
        m_status->setText(tr("Cannot write to %1.").arg(target));
        delete m_target;
        m_target = nullptr;
        return;
    }

    m_downloadButton->setEnabled(false);
    m_progress->setVisible(true);
    m_progress->setMaximum(0);   // until the camera has said how long it is

    // Gone, or another, once this download was cancelled.
    const QPointer<QSaveFile> file = m_target;
    m_client->download(recording, [this, file](QNetworkReply *reply, int, const QString &error) {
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
        // Written as it arrives rather than buffered: these files run to
        // hundreds of megabytes and there is no reason to hold one in memory.
        connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
            if (m_target->write(reply->readAll()) < 0)
                reply->abort();
        });
        connect(reply, &QNetworkReply::downloadProgress, this,
                [this](qint64 received, qint64 total) {
                    if (total > 0) {
                        m_progress->setMaximum(100);
                        m_progress->setValue(int(received * 100 / total));
                    }
                });
        connect(reply, &QNetworkReply::finished, this, [this, reply] {
            m_download = nullptr;
            reply->deleteLater();
            if (reply->isReadable())
                m_target->write(reply->readAll());
            if (m_target->error() != QFileDevice::NoError)
                finishDownload(m_target->errorString());
            else if (reply->error() != QNetworkReply::NoError)
                finishDownload(HttpApiLink::errorText(reply));
            else
                finishDownload({});
        });
    });
}

void PlaybackBrowser::finishDownload(QString error)
{
    const QString target = m_target->fileName();
    if (!error.isEmpty())
        m_target->cancelWriting();
    else if (!m_target->commit())
        error = tr("Cannot save to %1: %2").arg(target, m_target->errorString());
    delete std::exchange(m_target, nullptr);

    m_progress->setVisible(false);
    onSelectionChanged();
    m_status->setStyleSheet(error.isEmpty() ? QStringLiteral("color:#27ae60;")
                                            : QStringLiteral("color:#c0392b;"));
    m_status->setText(error.isEmpty() ? tr("Saved to %1").arg(target)
                                      : tr("Download failed: %1").arg(error));
}

} // namespace leolink
