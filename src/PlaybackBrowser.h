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
class QNetworkAccessManager;
class QNetworkReply;
class QSaveFile;

namespace leolink {

/// Lists recordings held on the camera and fetches them.
///
/// **Untested against real hardware.** The development camera has no SD card
/// fitted, so the API answers -17 to every search and there was nothing to
/// verify the file listing or the download against. The commands and their
/// shapes come from the documented API — see docs/protocol.md — and the code
/// reports what the camera actually said rather than guessing, so a first run
/// with a card in should show plainly where reality differs.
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
    void onDownload();

private:
    /// Ends a download in progress and removes its half-written file.
    void cancelDownload();

    CameraConfig m_camera;
    ReolinkClient *m_client;
    QNetworkAccessManager *m_net;
    QList<Recording> m_recordings;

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
    /// Written beside the chosen name and put in its place only once the
    /// whole recording is in, so an old file of that name survives a failure.
    QSaveFile *m_target{nullptr};
};

} // namespace leolink
