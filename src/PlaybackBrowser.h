// Browse and fetch what the camera has on its SD card.
#pragma once

#include <QDialog>
#include <QList>

#include "Config.h"
#include "ReolinkClient.h"

class QComboBox;
class QDateEdit;
class QLabel;
class QProgressBar;
class QPushButton;
class QTableWidget;
class QNetworkReply;
class QSaveFile;

namespace leolink {

/// Lists recordings held on the camera and fetches them.
///
/// Tried on an E1 Zoom and a Video Doorbell, which differ in more than one
/// way: see "Recordings on the card" in docs/protocol.md.
class PlaybackBrowser : public QDialog {
    Q_OBJECT

public:
    PlaybackBrowser(const CameraConfig &camera, QWidget *parent = nullptr);
    ~PlaybackBrowser() override;

    /// Fetches `recording` into `target`. The Download… button reaches this
    /// once a place has been picked; public so a test can drive it without the
    /// file dialog.
    void downloadTo(const Recording &recording, const QString &target);

    /// Ends a download in progress as well as closing the dialog.
    void reject() override;

private slots:
    void onSearch();
    void onRecordingsReady(const QList<Recording> &recordings);
    void onFailed(const QString &reason);
    void onSelectionChanged();
    void onPlay();
    /// Hands a recording's address to the player.
    void play(const QUrl &url);
    void onDownload();

private:
    /// Whether the camera is being asked something: one question at a time,
    /// so no answer is taken for another's.
    void setAsking(bool asking);
    /// Puts the file in its place, or drops it if there was an error, and says so.
    void finishDownload(QString error);
    /// Ends a download in progress and removes its half-written file.
    void cancelDownload();

    CameraConfig m_camera;
    ReolinkClient *m_client;
    QList<Recording> m_recordings;
    bool m_asking{false};

    QDateEdit *m_from{nullptr};
    QDateEdit *m_to{nullptr};
    QComboBox *m_streamType{nullptr};
    QPushButton *m_searchButton{nullptr};
    QTableWidget *m_table{nullptr};
    QPushButton *m_playButton{nullptr};
    QPushButton *m_downloadButton{nullptr};
    QProgressBar *m_progress{nullptr};
    QLabel *m_status{nullptr};

    QNetworkReply *m_download{nullptr};
    /// Set for as long as a download lasts.
    /// Written beside the chosen name and put in its place only once the
    /// whole recording is in, so an old file of that name survives a failure.
    QSaveFile *m_target{nullptr};
};

} // namespace leolink
