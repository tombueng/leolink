// Settings that live on the camera: encoder, picture, day/night, OSD.
#pragma once

#include <optional>

#include <QAbstractButton>
#include <QDialog>
#include <QSet>
#include <QHash>
#include <QMap>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>

#include "Config.h"

class QCheckBox;
class QComboBox;
class QGroupBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QListWidget;
class QPushButton;
class QSlider;
class QSpinBox;
class QStackedWidget;
class QTableWidget;

namespace leolink {

class ActionEditor;
class ReolinkClient;
class SectionEditor;
class SignalIndicator;

/// Everything about one camera, in two halves.
///
/// **In leolink** — how this machine treats the camera: where motion is
/// noticed, what happens when it is, whether it is recorded here. Editable
/// whether or not the camera answers, because none of it needs the camera.
///
/// **In the camera** — settings written into the device: encoder, picture,
/// its own detector, its own recording. Every control here is built from what
/// the camera reports through `action=1`: resolutions, bit rates, frame rates
/// and profiles all come from its own `range` document. Nothing is hardcoded,
/// which is what lets one dialog serve models with entirely different
/// capabilities — and why a setting the camera cannot do simply does not
/// appear.
///
/// The camera half is applied with a button because writing to the device is
/// slow and restarts the stream. The leolink half is kept on close, and the
/// caller reads it back with cameraConfig().
class CameraSettingsDialog : public QDialog {
    Q_OBJECT

public:
    CameraSettingsDialog(const CameraConfig &camera, QWidget *parent = nullptr);

    /// The camera as edited here. Only meaningful once exec() returned
    /// Accepted, which closing the dialog does.
    CameraConfig cameraConfig() const { return m_camera; }

    /// Prints what the dialog ended up looking like and holding. Used by
    /// LEOLINK_DIALOG_TEST; there is no other way to check a dialog from
    /// outside the process.
    void reportForTesting() const;

    /// Closes, except while a firmware package is being sent.
    void done(int result) override;
    /// Esc and the window's X follow the Close button: the leolink half of
    /// the dialog is kept on closing, so they are accepts too, not rejects.
    void reject() override;

signals:
    /// The camera's encoder was changed, so its stream has just restarted.
    void streamReconfigured();

private slots:
    void onSectionReady(const QString &command, const QJsonObject &value,
                        const QJsonObject &ranges);
    void onSectionApplied(const QString &command);
    void onSectionApplyFailed(const QString &command, int rspCode, const QString &reason);
    void onFailed(const QString &reason);
    void writeEnded();
    void onApply();
    void onReboot();
    void onNetworkInfo(const QJsonObject &info);
    void onScanWifi();
    void onWifiNetworks(const QJsonArray &networks);
    void onJoinWifi();
    void onAddUser();
    void onDeleteUser();
    void onChangePassword();
    void onFormatStorage();
    void onInstallFirmwareFile();
    /// The camera's alarm section: detection grid, week of hours, sensitivity
    /// bands. Too structured for a generated form, so it is handled here.
    void onAlarmReady(const QJsonObject &alarm);
    void onEditDetectionArea();
    void onEditDetectionSchedule();
    void onEditRecordingSchedule();
    void onMaskReady(const QJsonObject &mask, const QJsonObject &range);
    void onEditPrivacyMask();
    void onProbeCapabilities();
    void onCapabilities(const QMap<QString, QString> &results);
    void onEditMotionZones();
    /// Stores the leolink half back into m_camera and closes.
    void onDone();

public:
    /// The motion form's edits, folded into the alarm section it shares with
    /// the area and schedule editors. Only a field the form changed from
    /// `original` is taken: the form hands back every field it shows, and
    /// taking the unchanged ones would undo an edit made to the area or the
    /// schedule meanwhile. True when the form changed anything.
    static bool mergeFormEdits(QJsonObject &alarm, const QJsonObject &form,
                               const QJsonObject &original)
    {
        bool changed = false;
        for (auto f = form.constBegin(); f != form.constEnd(); ++f) {
            if (f.value() != original.value(f.key())) {
                alarm[f.key()] = f.value();
                changed = true;
            }
        }
        return changed;
    }

private:
    // ── the leolink half ────────────────────────────────────────────────────
    void buildWatchTab();
    void buildRecordTab();
    void buildReactionTab();
    void buildPlaybackTab();
    void storeLeolinkSettings();
    /// Keeps the new password of the account leolink signs in with, wherever
    /// this camera keeps its password.
    void storeOwnPassword(const QString &password);
    /// Rough disk cost of the round-the-clock archive, from what the stream is
    /// actually delivering. A number in gigabytes stops this being a setting
    /// people turn on once and discover a week later.
    void refreshArchiveEstimate();

    void buildEncoderTab();
    void buildPictureTab();
    void buildMaintenanceTab();
    void buildAboutTab();
    /// Fills one line of the About page; empty values leave it as it was.
    void setAbout(const QString &key, const QString &value);
    void buildNetworkTab();
    void buildMobileTab();
    void buildPictureSections();
    void buildOverlayTab();
    void buildDetectionTab();
    void buildRecordingTab();
    void buildAlertTab();
    void buildTimeTab();
    void buildUserTab();

    /// Starts a group in the navigation list. The heading is a plain,
    /// unselectable row: the two halves have to read as two halves, and a tab
    /// bar cannot say that.
    void beginSection(const QString &title);
    /// Adds a page under the current section, wrapped so the dialog stays
    /// resizable.
    void addPage(QWidget *page, const QString &title);
    /// Asks the camera for everything the device half needs. Called on opening
    /// and again by the retry button.
    void queryCamera();

    /// Creates an editor for one camera section and registers it so the reply
    /// to Get<name> lands in the right place.
    SectionEditor *addSection(QWidget *page, const QString &command,
                              const QString &title,
                              const QList<struct FieldSpec> &fields,
                              bool perChannel = true);
    /// Fills one stream's controls from the camera's range document.
    void populateStream(const QString &which, const QJsonObject &value,
                        const QJsonObject &range);
    QJsonObject collectEncoder() const;
    QJsonObject collectImage() const;
    QJsonObject collectAlarm() const;
    void refreshMaskSummary();
    /// Edits a schedule in place, asking which kind of event first on the
    /// cameras that keep one week per kind. Returns true if anything changed.
    /// Whether `week` is the 168 hours this dialog edits. Says so, and
    /// leaves it alone, when it is not.
    bool scheduleUnderstood(const QString &week);
    bool editSchedule(QJsonObject &schedule, const QString &title,
                      const QString &explanation);
    static QString describeAlarmType(const QString &key);
    /// "GetPushV20" → "GetPush": the older command for the same section, or
    /// nothing.
    static QString olderFormOf(const QString &command);
    /// Resolution the camera's own pixel coordinates refer to.
    QSize mainStreamSize() const;

    CameraConfig m_camera;
    ReolinkClient *m_client;
    QListWidget *m_nav;
    QStackedWidget *m_stack;
    QLabel *m_status;
    QPushButton *m_applyButton;
    QPushButton *m_retryButton{nullptr};
    QPushButton *m_rebootButton{nullptr};

    // ── the leolink half ────────────────────────────────────────────────────
    QComboBox *m_motionSource{nullptr};
    QPushButton *m_zonesButton{nullptr};
    QSpinBox *m_sensitivity{nullptr};
    QSpinBox *m_minArea{nullptr};
    QCheckBox *m_audioDetection{nullptr};
    QSpinBox *m_audioThreshold{nullptr};
    QSpinBox *m_audioHold{nullptr};
    /// The zone mask between opening the zone editor and closing the dialog:
    /// the editor is modal and has nowhere else to leave it.
    QString m_zones;
    QCheckBox *m_recordOnMotion{nullptr};
    QSpinBox *m_recordTrailing{nullptr};
    QSpinBox *m_recordPre{nullptr};
    QCheckBox *m_continuous{nullptr};
    QSpinBox *m_retentionHours{nullptr};
    QSpinBox *m_segmentMinutes{nullptr};
    QLabel *m_archiveEstimate{nullptr};
    QComboBox *m_actionScope{nullptr};
    ActionEditor *m_actions{nullptr};
    QCheckBox *m_muted{nullptr};
    QSpinBox *m_volume{nullptr};
    QLabel *m_networkInfo{nullptr};
    SignalIndicator *m_signal{nullptr};
    QComboBox *m_wifiNetworks{nullptr};
    /// Explains duplicate names after a scan; a mesh is the usual reason.
    QLabel *m_wifiHint{nullptr};
    QLineEdit *m_wifiPassword{nullptr};
    QPushButton *m_wifiScanButton{nullptr};
    QPushButton *m_wifiJoinButton{nullptr};
    QTableWidget *m_userTable{nullptr};

    // ── detection ───────────────────────────────────────────────────────────
    QGroupBox *m_alarmBox{nullptr};
    QPushButton *m_areaButton{nullptr};
    QPushButton *m_detectionScheduleButton{nullptr};
    QTableWidget *m_sensitivityTable{nullptr};
    /// The alarm section as the camera sent it, edited in place. Written back
    /// whole: Set* replaces the structure, and a field left out is a field
    /// reset.
    QJsonObject m_alarm;
    /// Which spelling this camera answered to: GetAlarm or GetMdAlarm.
    QString m_alarmCommand;
    /// Newer firmware keeps the bands under newSens and says so with
    /// useNewSens; editing the other copy would have no effect.
    bool m_usesNewSens{false};
    /// From pressing Install until the last piece of the package has gone.
    bool m_sendingFirmware{false};
    bool m_alarmDirty{false};
    /// Stops the table's own signals from marking the dialog dirty while it is
    /// being filled.
    bool m_loadingAlarm{false};

    // ── privacy ─────────────────────────────────────────────────────────────
    QPushButton *m_maskButton{nullptr};
    QLabel *m_maskSummary{nullptr};
    QJsonObject m_mask;
    int m_maskMaximum{4};
    bool m_maskDirty{false};

    // ── recording ───────────────────────────────────────────────────────────
    QPushButton *m_recordScheduleButton{nullptr};
    QJsonObject m_recording;
    bool m_recordingDirty{false};
    QLabel *m_performance{nullptr};
    QPlainTextEdit *m_capabilities{nullptr};
    /// The same list in a form worth pasting into a bug report.
    QString m_capabilityReport;
    QLabel *m_firmware{nullptr};
    /// The About page's values, by field: "model", "firmware", "mac", …
    QMap<QString, QLabel *> m_about;
    QPushButton *m_checkFirmwareButton{nullptr};
    /// Says why the user list is empty, rather than leaving an empty table.
    QLabel *m_userStatus{nullptr};
    QPushButton *m_upgradeButton{nullptr};
    QPushButton *m_installFileButton{nullptr};
    /// What the camera says it is, for checking a package against.
    /// A new password for the account leolink signs in with, sent to the
    /// camera and kept until it says it has taken it.
    std::optional<QString> m_ownPassword;
    QString m_hardVer;
    QString m_firmVer;
    /// The build an install is expected to bring, 0 for "whatever Reolink
    /// offered", which the online update does not say in a comparable form.
    int m_awaitedBuild{0};

    /// What the camera last told us, kept so that writing back only changes
    /// the fields the user touched — Set* wants the whole structure, and
    /// inventing the untouched half would overwrite settings we never showed.
    QJsonObject m_encValue;
    QJsonObject m_encRange;
    QJsonObject m_imageValue;

    /// Generated sections, keyed by the Get command that fills them. Writing
    /// back turns Get into Set, which is how this API is shaped throughout.
    QHash<QString, SectionEditor *> m_sections;
    QHash<QString, QJsonObject> m_sectionParams;
    /// Wrapper key inside the reply, e.g. GetIsp → "Isp".
    QHash<QString, QString> m_sectionWrappers;

    struct StreamControls {
        QComboBox *size{nullptr};
        QComboBox *frameRate{nullptr};
        QComboBox *bitRate{nullptr};
        QComboBox *profile{nullptr};
    };
    StreamControls m_main;
    StreamControls m_sub;
    /// The camera's microphone, which lives in the encoder settings.
    QCheckBox *m_encAudio{nullptr};

    QSlider *m_bright{nullptr};
    QSlider *m_contrast{nullptr};
    QSlider *m_saturation{nullptr};
    QSlider *m_sharpen{nullptr};
    QSlider *m_hue{nullptr};

    int m_pending{0};   ///< outstanding writes, so status only clears at the end
    /// Section reads asked for and not yet answered either way. Apply waits
    /// for them: see refreshApply().
    int m_readsPending{0};
    /// Each write under way, as sent: on success it becomes what the camera
    /// has, which later Applies are compared with.
    QHash<QString, QJsonObject> m_sent;
    void write(const QString &command, const QJsonObject &param);
    void adoptWritten(const QString &command);
    /// Buttons disabled while their action waits for the camera's answer.
    /// A failure brings back these, not every button there is.
    QSet<QAbstractButton *> m_waiting;
    void waitOn(QAbstractButton *button)
    {
        button->setEnabled(false);
        m_waiting.insert(button);
    }
    /// A section read, counted in m_readsPending.
    void fetch(const QString &command, const QJsonObject &param = {});
    void readEnded();
    /// Apply is offered when nothing is being read or written.
    void refreshApply();
    bool m_wroteSomething{false};
    bool m_writeFailed{false};
};

} // namespace leolink
