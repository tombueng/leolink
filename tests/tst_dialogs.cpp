// The two dialogs everything starts from: the camera list, where cameras are
// added, and a camera's own settings — driven the way a person would.

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QSignalSpy>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTableWidget>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>

#include "ActionEditor.h"
#include "CameraSettingsDialog.h"
#include "Config.h"
#include "Discovery.h"
#include "EventLog.h"
#include "DetectionKind.h"
#include "EventLogDialog.h"
#include "FakeCamera.h"
#include "FakeWebServer.h"
#include "HttpApiLink.h"
#include "Keyring.h"
#include "PlaybackBrowser.h"
#include "ReolinkClient.h"
#include "SectionEditor.h"
#include "SettingsDialog.h"

using namespace leolink;

namespace {

const QString kPassword = QStringLiteral("not-a-real-password");

QPushButton *button(QWidget *in, const QString &text)
{
    for (QPushButton *b : in->findChildren<QPushButton *>())
        if (b->text().remove(QLatin1Char('&')) == text)
            return b;
    return nullptr;
}

QLineEdit *field(QWidget *in, const QString &placeholder)
{
    for (QLineEdit *e : in->findChildren<QLineEdit *>())
        if (e->placeholderText() == placeholder)
            return e;
    return nullptr;
}

/// Answers the next message box with `answer`, as a person would.
void answerNextMessageBox(QMessageBox::StandardButton answer)
{
    QTimer::singleShot(0, [answer] {
        for (int i = 0; i < 100; ++i) {
            if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                box->button(answer)->click();
                return;
            }
            QTest::qWait(20);
        }
    });
}

QString canonical(const QString &xml)
{
    QDomDocument doc;
    doc.setContent(xml);
    return doc.toString(-1);
}

/// An HTTP API that knows one camera, the E1 Zoom of the fixtures.
FakeWebServer::Response httpCamera(const FakeWebServer::Request &request)
{
    const QJsonObject entry = QJsonDocument::fromJson(request.body).array().first().toObject();
    const QString cmd = entry.value(QStringLiteral("cmd")).toString();
    QJsonObject reply;
    if (cmd == QLatin1String("Login")) {
        reply = {{QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                 {QStringLiteral("value"),
                  QJsonObject{{QStringLiteral("Token"), QJsonObject{{QStringLiteral("name"), QStringLiteral("t")}}}}}};
    } else {
        QFile f(QStringLiteral(LEOLINK_FIXTURES "/e1zoom/http/") + cmd + QStringLiteral(".json"));
        reply = f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object()
                                            : QJsonObject{{QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 1}};
    }
    FakeWebServer::Response r;
    r.body = QJsonDocument(QJsonArray{reply}).toJson();
    return r;
}

} // namespace

class TestDialogs : public QObject {
    Q_OBJECT

private slots:
    /// A table takes Tab for moving between its own cells unless told not
    /// to, and none was: Tab and Shift+Tab went round the cells for ever, and
    /// Apply or Close could not be reached from the keyboard.
    void tabLeavesEveryTable()
    {
        CameraConfig c;
        c.id = QStringLiteral("tab");
        c.name = QStringLiteral("tab");
        c.host = QStringLiteral("192.0.2.17");
        Config config;
        config.cameras = {c};
        EventLog log;
        EventLogDialog events(config, &log);
        SettingsDialog settings(config);
        CameraSettingsDialog camera(c);
        PlaybackBrowser playback(c);
        int tables = 0;
        for (QWidget *w : {static_cast<QWidget *>(&events), static_cast<QWidget *>(&settings),
                           static_cast<QWidget *>(&camera), static_cast<QWidget *>(&playback)}) {
            for (QTableWidget *t : w->findChildren<QTableWidget *>()) {
                ++tables;
                QVERIFY2(!t->tabKeyNavigation(), qPrintable(w->metaObject()->className()));
            }
        }
        QCOMPARE(tables, 5);   // events, grid, users, sensitivity bands, recordings

        // And what that means, in the event log.
        events.show();
        QVERIFY(QTest::qWaitForWindowExposed(&events));
        auto *table = events.findChild<QTableWidget *>();
        table->setFocus();
        QTRY_VERIFY(table->hasFocus());
        QTest::keyClick(table, Qt::Key_Tab);
        QVERIFY(!table->hasFocus());
    }

    /// The newest event is picked when the window opens. Filtered to another
    /// camera, that camera's event is row 0 in its place: the row picked did
    /// not change, and the pane went on showing the first camera's event.
    void eventLogPaneFollowsTheFilter()
    {
        EventLog log;
        log.clear();
        Config config;
        for (const QString &name : {QStringLiteral("Beta"), QStringLiteral("Alpha")}) {
            CameraConfig c;
            c.id = name.toLower();
            c.name = name;
            config.cameras.append(c);
            EventEntry e;
            e.time = QDateTime::currentDateTime().addSecs(name == QLatin1String("Alpha") ? 10 : 0);
            e.cameraId = c.id;
            e.cameraName = name;
            e.type = QStringLiteral("motion");
            e.message = QStringLiteral("%1 moved").arg(name);
            log.append(e);
        }
        EventLogDialog dialog(config, &log);
        const auto pane = [&dialog] {
            QString text;
            for (QLabel *label : dialog.findChildren<QLabel *>())
                if (label->wordWrap())
                    text += label->text();
            return text;
        };
        QVERIFY2(pane().contains(QLatin1String("Alpha")), qPrintable(pane()));

        auto *camera = dialog.findChildren<QComboBox *>().value(0);
        QVERIFY(camera);
        camera->setCurrentIndex(camera->findData(QStringLiteral("beta")));
        auto *table = dialog.findChild<QTableWidget *>();
        QCOMPARE(table->rowCount(), 1);
        QVERIFY2(pane().contains(QLatin1String("Beta")) && !pane().contains(QLatin1String("Alpha")), qPrintable(pane()));
        log.clear();
    }

    void actionEditorKeepsActingAgain()
    {
        leolink::ActionEditor editor;
        QVERIFY(!editor.actions().againWhenRecognised);
        leolink::ActionConfig actions;
        actions.againWhenRecognised = true;
        editor.setActions(actions);
        QVERIFY(editor.actions().againWhenRecognised);
    }

    /// An event the camera put a name to can be found by it, and says so.
    void eventLogFiltersByKind()
    {
        EventLog log;
        log.clear();
        for (const QStringList &kinds : {QStringList(), QStringList{QStringLiteral("person")},
                                         QStringList{QStringLiteral("person"), QStringLiteral("vehicle")}}) {
            EventEntry e;
            e.time = QDateTime::currentDateTime();
            e.type = QStringLiteral("motion");
            e.message = leolink::detectionMessage(kinds);
            e.kinds = kinds;
            log.append(e);
        }
        EventLogDialog dialog(Config(), &log);
        auto *type = dialog.findChildren<QComboBox *>().value(1);
        auto *table = dialog.findChild<QTableWidget *>();
        QVERIFY(type && table);
        const auto rows = [&](const QString &name) {
            type->setCurrentIndex(type->findText(name));
            return table->rowCount();
        };
        QCOMPARE(rows(QStringLiteral("Person")), 2);
        QCOMPARE(table->item(0, 2)->text(), QStringLiteral("Detected: Person, Vehicle"));
        QCOMPARE(rows(QStringLiteral("Vehicle")), 1);
        QCOMPARE(rows(QStringLiteral("Animal")), 0);
        QCOMPARE(rows(QStringLiteral("Motion")), 3);
        log.clear();
    }

    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        qputenv("LEOLINK_CONFIG", m_dir.filePath(QStringLiteral("config.json")).toUtf8());
    }

    // ── the camera list ─────────────────────────────────────────────────────

    /// Add, fill in, save, and it is in the file the next start reads.
    void addACamera()
    {
        SettingsDialog dialog{Config{}};
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        button(&dialog, QStringLiteral("Add"))->click();

        QLineEdit *host = field(&dialog, QStringLiteral("192.168.1.10 or camera.lan"));
        QVERIFY(host);
        host->setText(QStringLiteral("192.0.2.10"));
        auto *list = dialog.findChild<QListWidget *>();
        QCOMPARE(list->count(), 1);

        dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        QCOMPARE(dialog.QDialog::result(), int(QDialog::Accepted));
        const Config result = dialog.SettingsDialog::result();
        QCOMPARE(result.cameras.size(), 1);
        const CameraConfig &c = result.cameras.first();
        QCOMPARE(c.host, QStringLiteral("192.0.2.10"));
        QVERIFY(!c.id.isEmpty());
        // New cameras find their own way to the picture; old ones keep theirs.
        QCOMPARE(c.transport, QStringLiteral("auto"));

        QVERIFY(result.save());
        QCOMPARE(Config::load().cameras.first().host, QStringLiteral("192.0.2.10"));
    }

    void cameraWithoutAnAddressIsNotSaved()
    {
        SettingsDialog dialog{Config{}};
        dialog.show();
        button(&dialog, QStringLiteral("Add"))->click();
        answerNextMessageBox(QMessageBox::Ok);
        dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        QVERIFY(dialog.QDialog::result() != int(QDialog::Accepted));
    }

    void removeACamera()
    {
        Config config;
        for (const char *host : {"192.0.2.10", "192.0.2.11"}) {
            CameraConfig c;
            c.id = Config::newId();
            c.host = QLatin1String(host);
            config.cameras.append(c);
        }
        SettingsDialog dialog{config};
        dialog.show();
        auto *list = dialog.findChild<QListWidget *>();
        list->setCurrentRow(0);
        answerNextMessageBox(QMessageBox::Yes);
        button(&dialog, QStringLiteral("Remove"))->click();
        QCOMPARE(list->count(), 1);
        dialog.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Save)->click();
        QCOMPARE(dialog.SettingsDialog::result().cameras.size(), 1);
        QCOMPARE(dialog.SettingsDialog::result().cameras.first().host, QStringLiteral("192.0.2.11"));
    }

    /// A scan stopped part way left its handlers connected, so the next scan
    /// ended with a result window for each: two pickers, or two "none found".
    void stoppedScanLeavesNothingBehind()
    {
        SettingsDialog dialog{Config{}};
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));
        auto *discovery = dialog.findChild<Discovery *>();
        QVERIFY(discovery);

        for (int stopped = 0; stopped < 2; ++stopped) {
            button(&dialog, QStringLiteral("Scan network…"))->click();
            QProgressDialog *progress = nullptr;
            for (QProgressDialog *p : dialog.findChildren<QProgressDialog *>())
                if (p->isVisible())
                    progress = p;
            QVERIFY(progress);
            button(progress, QStringLiteral("Stop"))->click();
        }

        // Every result window that opens is counted and dismissed.
        int shown = 0;
        QTimer closer;
        connect(&closer, &QTimer::timeout, &dialog, [&shown] {
            if (auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                if (!qobject_cast<QProgressDialog *>(modal)) {
                    ++shown;
                    modal->reject();
                }
            }
        });
        closer.start(20);

        button(&dialog, QStringLiteral("Scan network…"))->click();
        discovery->stop();
        emit discovery->finished(0);
        QTest::qWait(300);
        QCOMPARE(shown, 1);
        // Nothing of the scans is left on screen.
        for (QProgressDialog *p : dialog.findChildren<QProgressDialog *>())
            QVERIFY(!p->isVisible());
    }

    /// The Test button, against a camera that answers.
    void testACamera()
    {
        FakeWebServer server(httpCamera);
        Config config;
        CameraConfig c;
        c.id = Config::newId();
        c.host = QStringLiteral("192.0.2.10");
        c.password = kPassword;
        config.cameras.append(c);
        SettingsDialog dialog{config};
        dialog.show();
        for (ReolinkClient *client : dialog.findChildren<ReolinkClient *>())
            client->setNetwork(new RedirectingNetwork(server.port(), client));
        button(&dialog, QStringLiteral("Test connection"))->click();
        QTRY_VERIFY_WITH_TIMEOUT(
            [&dialog] {
                for (QLabel *l : dialog.findChildren<QLabel *>())
                    if (l->text().startsWith(QStringLiteral("✓")) && l->text().contains(QLatin1String("E1 Zoom")))
                        return true;
                return false;
            }(),
            5000);
    }

    /// A camera whose password moves out of the keyring, back to the file.
    /// The form's password field is empty for it — the password went into the
    /// keyring — so the file got an empty one and every login after was
    /// refused, while the keyring entry stayed behind. The password now
    /// comes out of the keyring into the file, and the entry goes.
    void leavingTheKeyringTakesThePasswordAlong()
    {
        Keyring::useMemoryForTests(true);
        Config config;
        CameraConfig c;
        c.id = QStringLiteral("kr000001");
        c.host = QStringLiteral("192.0.2.30");
        c.passwordSource = QStringLiteral("keyring");
        config.cameras = {c};
        QVERIFY(Keyring::write(Keyring::keyForCamera(c.id), kPassword));
        {
            SettingsDialog dialog{config};
            dialog.show();
            QComboBox *source = nullptr;
            for (QComboBox *box : dialog.findChildren<QComboBox *>())
                if (box->findData(QStringLiteral("keyring")) >= 0)
                    source = box;
            QVERIFY(source);
            QCOMPARE(source->currentData().toString(), QStringLiteral("keyring"));
            source->setCurrentIndex(source->findData(QStringLiteral("config")));

            auto *buttons = dialog.findChild<QDialogButtonBox *>();
            QVERIFY(buttons);
            emit buttons->accepted();
            QCOMPARE(dialog.QDialog::result(), int(QDialog::Accepted));
            const CameraConfig saved = dialog.result().cameras.value(0);
            QCOMPARE(saved.passwordSource, QStringLiteral("config"));
            QCOMPARE(saved.password, kPassword);
            // The entry is handed to the caller to remove once the file is
            // written; until then it may be the only copy.
            QCOMPARE(dialog.keyringToForget(),
                     QStringList{Keyring::keyForCamera(c.id)});
        }
        QCOMPARE(Keyring::read(Keyring::keyForCamera(c.id)), kPassword);
        Keyring::useMemoryForTests(false);
    }

    /// A new password typed for a camera kept in the keyring goes into the
    /// keyring, and the camera reads as before: no password of its own,
    /// source "keyring". Nothing that compared the two saw a change, so the
    /// streams kept signing in with the old password. Its epoch now moves.
    void aNewKeyringPasswordIsSeenAsAChange()
    {
        Keyring::useMemoryForTests(true);
        Config config;
        CameraConfig c;
        c.id = QStringLiteral("kr000003");
        c.host = QStringLiteral("192.0.2.32");
        c.passwordSource = QStringLiteral("keyring");
        config.cameras = {c};
        QVERIFY(Keyring::write(Keyring::keyForCamera(c.id), QStringLiteral("the old one")));
        for (int round = 1; round <= 2; ++round) {
            SettingsDialog dialog{config};
            dialog.show();
            QLineEdit *password = nullptr;
            for (QLineEdit *e : dialog.findChildren<QLineEdit *>())
                if (e->echoMode() == QLineEdit::Password && e->isVisibleTo(&dialog))
                    password = e;
            QVERIFY(password);
            password->setText(kPassword + QString::number(round));
            auto *buttons = dialog.findChild<QDialogButtonBox *>();
            QVERIFY(buttons);
            emit buttons->accepted();
            QCOMPARE(dialog.QDialog::result(), int(QDialog::Accepted));
            const CameraConfig saved = dialog.result().cameras.value(0);
            QVERIFY(saved.password.isEmpty());
            QCOMPARE(saved.passwordEpoch, config.cameras.value(0).passwordEpoch + 1);
            QVERIFY(!saved.sameLogin(config.cameras.value(0)));
            QCOMPARE(Keyring::read(Keyring::keyForCamera(c.id)), kPassword + QString::number(round));
            config = dialog.result();
        }
        Keyring::useMemoryForTests(false);
    }

    /// A Save that stops halfway, because the keyring would not hand one
    /// camera's password over, must not leave another camera's entry marked
    /// for removal. That camera put back on the keyring and saved again used
    /// to have its entry deleted on the way out, and no password anywhere.
    void aStoppedSaveForgetsNothing()
    {
        Keyring::useMemoryForTests(true);
        Config config;
        CameraConfig a;
        a.id = QStringLiteral("kr000001");
        a.host = QStringLiteral("192.0.2.30");
        a.passwordSource = QStringLiteral("keyring");
        CameraConfig b = a;
        b.id = QStringLiteral("kr000002");
        b.host = QStringLiteral("192.0.2.31");
        config.cameras = {a, b};
        QVERIFY(Keyring::write(Keyring::keyForCamera(a.id), kPassword));
        QVERIFY(Keyring::write(Keyring::keyForCamera(b.id), kPassword));
        Keyring::refuseReadForTests(Keyring::keyForCamera(b.id));
        {
            SettingsDialog dialog{config};
            dialog.show();
            auto *list = dialog.findChild<QListWidget *>();
            QVERIFY(list);
            QComboBox *source = nullptr;
            for (QComboBox *box : dialog.findChildren<QComboBox *>())
                if (box->findData(QStringLiteral("keyring")) >= 0)
                    source = box;
            QVERIFY(source);
            auto setSource = [&](int row, const char *where) {
                list->setCurrentRow(row);
                source->setCurrentIndex(source->findData(QLatin1String(where)));
            };
            auto *buttons = dialog.findChild<QDialogButtonBox *>();
            QVERIFY(buttons);

            // Both to the file: A comes out, B is refused, and Save stops.
            setSource(0, "config");
            setSource(1, "config");
            answerNextMessageBox(QMessageBox::Ok);
            emit buttons->accepted();
            QVERIFY(dialog.QDialog::result() != int(QDialog::Accepted));

            // Both back on the keyring, and saved.
            setSource(0, "keyring");
            setSource(1, "keyring");
            emit buttons->accepted();
            QCOMPARE(dialog.QDialog::result(), int(QDialog::Accepted));
            QVERIFY(dialog.keyringToForget().isEmpty());
            const Config saved = dialog.result();
            QCOMPARE(saved.cameras.value(0).passwordSource, QStringLiteral("keyring"));
            QCOMPARE(saved.cameras.value(1).passwordSource, QStringLiteral("keyring"));
        }
        QCOMPARE(Keyring::read(Keyring::keyForCamera(a.id)), kPassword);
        Keyring::useMemoryForTests(false);
    }

    /// A Test's answers are about the camera tested, whichever is selected
    /// when they come back. Selecting another camera while a recorder was
    /// being asked used to make the recorder's channels out of the other
    /// one's address and login.
    void testResultsStayWithTheTestedCamera()
    {
        FakeWebServer server([](const FakeWebServer::Request &request) {
            const QString cmd = QJsonDocument::fromJson(request.body).array().first().toObject()
                                    .value(QStringLiteral("cmd")).toString();
            FakeWebServer::Response r;
            if (cmd == QLatin1String("GetDevInfo")) {
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                             {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                             {QStringLiteral("value"), QJsonObject{{QStringLiteral("DevInfo"),
                                 QJsonObject{{QStringLiteral("model"), QStringLiteral("RLN8-410")},
                                             {QStringLiteral("channelNum"), 2}}}}}}})
                             .toJson();
                return r;
            }
            if (cmd == QLatin1String("GetChannelstatus")) {
                const QJsonArray status{
                    QJsonObject{{QStringLiteral("channel"), 0}, {QStringLiteral("online"), 1},
                                {QStringLiteral("name"), QStringLiteral("Drive")}},
                    QJsonObject{{QStringLiteral("channel"), 1}, {QStringLiteral("online"), 1},
                                {QStringLiteral("name"), QStringLiteral("Yard")}}};
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                             {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                             {QStringLiteral("value"), QJsonObject{{QStringLiteral("status"), status},
                                                                   {QStringLiteral("count"), 2}}}}})
                             .toJson();
                return r;
            }
            return httpCamera(request);
        });

        Config config;
        CameraConfig recorder;
        recorder.id = Config::newId();
        recorder.host = QStringLiteral("192.0.2.20");
        recorder.password = kPassword;
        CameraConfig other;
        other.id = Config::newId();
        other.name = QStringLiteral("Porch");
        other.host = QStringLiteral("192.0.2.21");
        other.password = QStringLiteral("another-one");
        config.cameras = {recorder, other};
        SettingsDialog dialog{config};
        dialog.show();
        for (ReolinkClient *client : dialog.findChildren<ReolinkClient *>())
            client->setNetwork(new RedirectingNetwork(server.port(), client));

        // Accept the channel picker when it comes up, as a person would.
        bool offered = false;
        QTimer person;
        connect(&person, &QTimer::timeout, &dialog, [&] {
            auto *picker = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (picker && picker->windowTitle() == QLatin1String("Cameras on this recorder")) {
                offered = true;
                picker->accept();
            }
        });
        person.start(50);

        auto *list = dialog.findChild<QListWidget *>();
        QVERIFY(list);
        list->setCurrentRow(0);
        button(&dialog, QStringLiteral("Test connection"))->click();
        list->setCurrentRow(1);                  // on to the other camera meanwhile

        QTRY_VERIFY_WITH_TIMEOUT(offered, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(list->count() >= 3, 5000);
        const Config result = dialog.result();
        int channels = 0;
        for (const CameraConfig &c : result.cameras) {
            if (c.name == QLatin1String("Drive") || c.name == QLatin1String("Yard")) {
                ++channels;
                QCOMPARE(c.host, recorder.host);   // the recorder's, not the porch's
                QCOMPARE(c.password, kPassword);
            }
            if (c.id == other.id) {
                QCOMPARE(c.host, other.host);      // and the porch left as it was
                QCOMPARE(c.name, other.name);
            }
        }
        QCOMPARE(channels, 2);
    }

    // ── a camera's own settings, over Baichuan ──────────────────────────────

    /// An E1 Pro, which has no web server: the dialog opens on what the camera
    /// is, and fills its pages from Baichuan.
    void cameraSettingsOverBaichuan()
    {
        FakeCamera camera(QStringLiteral("admin"), kPassword);
        camera.loadDocuments(QStringLiteral(LEOLINK_FIXTURES "/e1pro"));
        camera.begin();

        CameraSettingsDialog dialog(e1Pro(camera.port()));
        dialog.show();
        QTRY_VERIFY_WITH_TIMEOUT(hasLabel(dialog, QStringLiteral("v3.1.0.3149_2401092478")), 15000);
        QVERIFY(hasLabel(dialog, QStringLiteral("E1 Pro")));

        // The pages, filled from the camera: the picture, its processing, the
        // on-screen text, recognition, recording and the alerts.
        QTRY_COMPARE_WITH_TIMEOUT(brightness(dialog)->value(), 128, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("antiFlicker")), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("osdChannel")), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("people")), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("postRec")), 15000);
        QCOMPARE(editorWith(dialog, QStringLiteral("osdChannel"))->collect().value(QStringLiteral("osdChannel"))
                     .toObject().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Camera 3"));
        QVERIFY(!hasLabel(dialog, QStringLiteral("Cannot reach")));
    }

    /// Esc and the window's X close the dialog the way its Close button does:
    /// the leolink half is kept. They used to come out as a plain reject,
    /// whose result the caller dropped, so those edits — and a new password
    /// for the account leolink signs in with — were thrown away.
    void escKeepsTheLeolinkHalf()
    {
        CameraConfig c = e1Pro(0);
        // Asked at this address already, so the dialog does not go probing for
        // a camera this test does not start.
        c.caps.askedHost = QStringLiteral("127.0.0.1");
        CameraSettingsDialog dialog(c);
        dialog.show();
        QVERIFY(QTest::qWaitForWindowExposed(&dialog));

        // Something of the leolink half, by what it is: the motion
        // sensitivity spin box, range 1 to 10.
        QSpinBox *sensitivity = nullptr;
        for (QSpinBox *box : dialog.findChildren<QSpinBox *>())
            if (box->maximum() == 10)
                sensitivity = box;
        QVERIFY(sensitivity);
        const int changed = sensitivity->value() == 10 ? 9 : sensitivity->value() + 1;
        sensitivity->setValue(changed);

        QTest::keyClick(&dialog, Qt::Key_Escape);
        QCOMPARE(dialog.QDialog::result(), int(QDialog::Accepted));
        QCOMPARE(dialog.cameraConfig().motionSensitivity, changed);
    }

    /// Camera settings for a camera not asked yet — just added, or missed at
    /// startup — or asked at an address it has since left. It was read over
    /// its web server, and an E1, which has none, showed "Cannot reach" on
    /// every page. It is asked what it offers first now.
    void cameraSettingsAskFirst_data()
    {
        QTest::addColumn<bool>("moved");
        QTest::newRow("never asked") << false;
        QTest::newRow("asked at its old address") << true;
    }

    void cameraSettingsAskFirst()
    {
        QFETCH(bool, moved);
        for (quint16 port : {80, 443, 554, 1935, 8000}) {
            QTcpSocket probe;
            probe.connectToHost(QHostAddress::LocalHost, port);
            if (probe.waitForConnected(200))
                QSKIP("Something on this machine listens on a camera's port");
        }
        FakeCamera camera(QStringLiteral("admin"), kPassword);
        camera.loadDocuments(QStringLiteral(LEOLINK_FIXTURES "/e1pro"));
        camera.begin();

        CameraConfig c = e1Pro(camera.port());
        c.caps = {};
        if (moved) {
            c.caps.known = true;
            c.caps.http = true;   // what the camera at the old address had
            c.caps.askedHost = QStringLiteral("192.0.2.99");
        }
        CameraSettingsDialog dialog(c);
        dialog.show();
        QTRY_VERIFY_WITH_TIMEOUT(hasLabel(dialog, QStringLiteral("v3.1.0.3149_2401092478")), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("antiFlicker")), 15000);
        QVERIFY(!hasLabel(dialog, QStringLiteral("Cannot reach")));
        QVERIFY(dialog.cameraConfig().caps.baichuan);
        QCOMPARE(dialog.cameraConfig().caps.askedHost, QStringLiteral("127.0.0.1"));
    }

    /// Apply with nothing changed: the camera ends up exactly as it was.
    void applyingNothingChangesNothing()
    {
        FakeCamera camera(QStringLiteral("admin"), kPassword);
        camera.loadDocuments(QStringLiteral(LEOLINK_FIXTURES "/doorbell"));
        camera.begin();
        QMap<quint32, QString> before;
        for (quint32 msg = 0; msg < 400; ++msg)
            if (!camera.document(msg).isEmpty())
                before.insert(msg, canonical(camera.document(msg)));

        CameraSettingsDialog dialog(e1Pro(camera.port()));
        dialog.show();
        waitUntilLoaded(dialog);
        if (QTest::currentTestFailed())
            return;
        camera.clearRequests();
        QPushButton *apply = button(&dialog, QStringLiteral("Apply to camera"));
        QVERIFY(apply);
        if (apply->isEnabled())
            apply->click();
        QTest::qWait(2000);

        for (auto it = before.constBegin(); it != before.constEnd(); ++it)
            QCOMPARE(canonical(camera.document(it.key())), it.value());
    }

    /// One field changed reaches the camera, and nothing else does.
    void applyingAnEditWritesIt()
    {
        FakeCamera camera(QStringLiteral("admin"), kPassword);
        camera.loadDocuments(QStringLiteral(LEOLINK_FIXTURES "/doorbell"));
        camera.begin();

        CameraSettingsDialog dialog(e1Pro(camera.port()));
        dialog.show();
        waitUntilLoaded(dialog);
        if (QTest::currentTestFailed())
            return;
        const QString encoder = canonical(camera.document(56));
        const QString osd = canonical(camera.document(44));

        brightness(dialog)->setValue(200);
        // The form shows its own labels; the entry wanted is the one that
        // reads back as the API's "50HZ".
        SectionEditor *isp = editorWith(dialog, QStringLiteral("antiFlicker"));
        bool chosen = false;
        for (QComboBox *box : isp->findChildren<QComboBox *>()) {
            const int was = box->currentIndex();
            for (int i = 0; i < box->count() && !chosen; ++i) {
                box->setCurrentIndex(i);
                chosen = isp->collect().value(QStringLiteral("antiFlicker")).toString() == QLatin1String("50HZ");
            }
            if (chosen)
                break;
            box->setCurrentIndex(was);
        }
        QVERIFY(chosen);

        camera.clearRequests();
        button(&dialog, QStringLiteral("Apply to camera"))->click();
        QTRY_VERIFY_WITH_TIMEOUT(camera.document(26).contains(QLatin1String("<bright>200</bright>")), 10000);
        QTest::qWait(1500);
        QTRY_VERIFY_WITH_TIMEOUT(camera.document(26).contains(QLatin1String("<mode>50hz</mode>")), 10000);
        QCOMPARE(canonical(camera.document(56)), encoder);
        QCOMPARE(canonical(camera.document(44)), osd);
    }

    /// The motion form above the bands kept what it was first read with, and
    /// a second Apply wrote those old bands back over the new ones.
    void aSecondApplyKeepsTheNewBands()
    {
        FakeCamera camera(QStringLiteral("admin"), kPassword);
        camera.loadDocuments(QStringLiteral(LEOLINK_FIXTURES "/e1pro"));
        camera.begin();

        CameraSettingsDialog dialog(e1Pro(camera.port()));
        dialog.show();
        waitUntilLoaded(dialog);
        if (QTest::currentTestFailed())
            return;
        QTableWidget *bands = nullptr;
        for (QTableWidget *t : dialog.findChildren<QTableWidget *>())
            if (t->columnCount() == 3 && t->horizontalHeaderItem(2) &&
                t->horizontalHeaderItem(2)->text() == QLatin1String("Sensitivity"))
                bands = t;
        QVERIFY(bands);
        QTRY_VERIFY_WITH_TIMEOUT(bands->rowCount() > 0, 5000);
        auto *spin = qobject_cast<QSpinBox *>(bands->cellWidget(0, 2));
        QVERIFY(spin);
        const QString before = canonical(camera.document(46));
        spin->setValue(spin->value() == 25 ? 30 : 25);

        QPushButton *apply = button(&dialog, QStringLiteral("Apply to camera"));
        apply->click();
        QTRY_VERIFY_WITH_TIMEOUT(canonical(camera.document(46)) != before, 10000);
        QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 10000);
        const QString written = canonical(camera.document(46));

        apply->click();
        QTest::qWait(2000);
        QCOMPARE(canonical(camera.document(46)), written);
    }

    // ── a camera's own settings, over its web server ─────────────────────────

    /// An E1 Zoom over HTTPS. Asked the older GetPush, it takes its web server
    /// down, and every request after that answers 502; asked GetEmailV20 or
    /// GetPushV20 without a channel, it answers -4. Both together left the
    /// dialog half empty.
    void cameraSettingsOverHttp()
    {
        bool down = false;
        QStringList asked;
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            FakeWebServer::Response r;
            if (down) {
                r.status = 502;
                return r;
            }
            const QJsonObject entry = QJsonDocument::fromJson(request.body).array().first().toObject();
            const QString cmd = entry.value(QStringLiteral("cmd")).toString();
            asked << cmd;
            const bool channel = entry.value(QStringLiteral("param")).toObject().contains(QStringLiteral("channel"));
            if (cmd == QLatin1String("GetPush")) {
                down = true;
                r.status = 502;
                return r;
            }
            if ((cmd == QLatin1String("GetEmailV20") || cmd == QLatin1String("GetPushV20")) && !channel) {
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                             {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 1},
                             {QStringLiteral("error"), QJsonObject{{QStringLiteral("rspCode"), -4}}}}})
                             .toJson();
                return r;
            }
            if (cmd == QLatin1String("GetPushV20")) {
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                             {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                             {QStringLiteral("value"), QJsonObject{{QStringLiteral("Push"),
                                                                    QJsonObject{{QStringLiteral("enable"), 1}}}}}}})
                             .toJson();
                return r;
            }
            return httpCamera(request);
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });

        CameraConfig c;
        c.id = QStringLiteral("e1zoom");
        c.host = QStringLiteral("192.0.2.10");
        c.password = kPassword;
        c.caps.known = true;
        c.caps.https = true;
        c.caps.rtsp = true;
        c.caps.onvif = true;
        c.caps.baichuan = true;
        {
            CameraSettingsDialog dialog(c);
            dialog.show();
            QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("antiFlicker")), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("postRec")), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("smtpServer")), 15000);
            QTest::qWait(1000);
            QVERIFY2(!asked.contains(QStringLiteral("GetPush")), qPrintable(asked.join(QLatin1Char(' '))));
            QVERIFY(!down);
            QVERIFY(asked.contains(QStringLiteral("GetPushV20")));
        }
        ReolinkClient::setNetworkFactory(nullptr);
    }

    /// Apply comes back whatever the camera answers, and only says saved when
    /// nothing was refused.
    /// Changing the password of the account leolink itself signs in with. It
    /// used to warn and go ahead whatever was answered, and leave leolink's own
    /// copy as it was, so every later login used the old password and was
    /// turned down. It asks now, and keeps the new one once the camera has it.
    void changingLeolinksOwnPassword_data()
    {
        QTest::addColumn<bool>("confirm");
        QTest::addColumn<bool>("elsewhere");
        QTest::newRow("cancelled") << false << false;
        QTest::newRow("confirmed") << true << false;
        // The entry's Host was changed in the Cameras list, not saved yet, and
        // this is the other camera's password: not for the entry in the file.
        QTest::newRow("entry pointed at another camera") << true << true;
    }

    void changingLeolinksOwnPassword()
    {
        QFETCH(bool, confirm);
        QFETCH(bool, elsewhere);
        QStringList modified;
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            const QJsonObject entry = QJsonDocument::fromJson(request.body).array().first().toObject();
            const QString cmd = entry.value(QStringLiteral("cmd")).toString();
            FakeWebServer::Response r;
            if (cmd == QLatin1String("GetUser")) {
                const QJsonArray users{QJsonObject{{QStringLiteral("userName"), QStringLiteral("admin")},
                                                   {QStringLiteral("level"), QStringLiteral("admin")}},
                                       QJsonObject{{QStringLiteral("userName"), QStringLiteral("viewer")},
                                                   {QStringLiteral("level"), QStringLiteral("guest")}}};
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                             {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                             {QStringLiteral("value"), QJsonObject{{QStringLiteral("User"), users}}}}})
                             .toJson();
                return r;
            }
            if (cmd == QLatin1String("ModifyUser")) {
                modified << entry.value(QStringLiteral("param")).toObject()
                                .value(QStringLiteral("User")).toObject()
                                .value(QStringLiteral("userName")).toString();
                r.body = QJsonDocument(QJsonArray{QJsonObject{{QStringLiteral("cmd"), cmd},
                                                              {QStringLiteral("code"), 0}}})
                             .toJson();
                return r;
            }
            return httpCamera(request);
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });

        CameraConfig c;
        c.id = QStringLiteral("e1zoom");
        c.host = QStringLiteral("192.0.2.10");
        c.password = kPassword;
        c.caps.known = true;
        c.caps.https = true;
        // In the file already, as a camera being edited from the Cameras list
        // is: that list can still be cancelled after this dialog closes.
        {
            Config onDisk;
            onDisk.cameras = {c};
            if (elsewhere)
                onDisk.cameras[0].host = QStringLiteral("192.0.2.9");
            QVERIFY(onDisk.save());
        }
        {
            CameraSettingsDialog dialog(c);
            dialog.show();
            auto *users = dialog.findChild<QTableWidget *>();
            QVERIFY(users);
            QTRY_COMPARE_WITH_TIMEOUT(users->rowCount(), 2, 15000);
            for (int row = 0; row < users->rowCount(); ++row)
                if (users->item(row, 0)->text() == QLatin1String("admin"))
                    users->selectRow(row);

            // The new password is typed, then the question answered.
            int asked = 0;
            QTimer person;
            connect(&person, &QTimer::timeout, &dialog, [&] {
                QWidget *modal = QApplication::activeModalWidget();
                if (auto *input = qobject_cast<QInputDialog *>(modal)) {
                    input->setTextValue(QStringLiteral("the new one"));
                    input->accept();
                } else if (auto *box = qobject_cast<QMessageBox *>(modal)) {
                    ++asked;
                    QAbstractButton *answer =
                        box->button(confirm ? QMessageBox::Yes : QMessageBox::Cancel);
                    (answer ? answer : box->defaultButton())->click();
                }
            });
            person.start(20);
            button(&dialog, QStringLiteral("Change password…"))->click();
            QCOMPARE(asked, 1);

            if (elsewhere) {
                QTRY_COMPARE_WITH_TIMEOUT(modified, QStringList{QStringLiteral("admin")}, 10000);
                QTRY_COMPARE_WITH_TIMEOUT(dialog.cameraConfig().password,
                                          QStringLiteral("the new one"), 10000);
                // Held for the Cameras list's Save, and the user is told so.
                QTRY_COMPARE_WITH_TIMEOUT(asked, 2, 5000);
                QCOMPARE(Config::load().cameras.value(0).password, kPassword);
                QCOMPARE(Config::load().cameras.value(0).host, QStringLiteral("192.0.2.9"));
            } else if (confirm) {
                QTRY_COMPARE_WITH_TIMEOUT(modified, QStringList{QStringLiteral("admin")}, 10000);
                QTRY_COMPARE_WITH_TIMEOUT(dialog.cameraConfig().password,
                                          QStringLiteral("the new one"), 10000);
                // On disk at once, not only once the outer list is saved: the
                // camera has it already, and a cancelled list would otherwise
                // leave leolink signing in with the old one.
                QCOMPARE(Config::load().cameras.value(0).password,
                         QStringLiteral("the new one"));
            } else {
                QTest::qWait(500);
                QVERIFY(modified.isEmpty());
                QCOMPARE(dialog.cameraConfig().password, kPassword);
                QCOMPARE(Config::load().cameras.value(0).password, kPassword);
            }
        }
        ReolinkClient::setNetworkFactory(nullptr);
    }

    /// Apply was offered before every section had been read, and a read
    /// that failed was counted against the writes: a refusal re-enabled it
    /// while writes were still under way, and "Saved." could follow a
    /// refusal. Apply now waits for the reads; writes are counted by their
    /// own replies alone; and a refusal stays on screen.
    void applyWaitsForReadsAndCountsOnlyWrites()
    {
        int writes = 0;
        int writesDone = 0;
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            const QString cmd = QJsonDocument::fromJson(request.body).array().first().toObject()
                                    .value(QStringLiteral("cmd")).toString();
            FakeWebServer::Response r;
            const auto failure = [&cmd](int code) {
                return QJsonDocument(QJsonArray{QJsonObject{
                           {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 1},
                           {QStringLiteral("error"), QJsonObject{{QStringLiteral("rspCode"), code}}}}})
                    .toJson();
            };
            if (cmd == QLatin1String("GetAutoMaint")) {   // slow, then a real failure
                r.delayMs = 2500;
                r.body = failure(-1);
                return r;
            }
            if (!cmd.startsWith(QLatin1String("Set")))
                return httpCamera(request);
            if (++writes == 1) {                          // the first write refused, at once
                r.body = failure(-4);
                return r;
            }
            r.delayMs = 600;                              // the rest succeed, slowly
            r.body = QJsonDocument(QJsonArray{QJsonObject{{QStringLiteral("cmd"), cmd},
                                                          {QStringLiteral("code"), 0}}})
                         .toJson();
            QTimer::singleShot(600, &server, [&writesDone] { ++writesDone; });
            return r;
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });

        CameraConfig c;
        c.id = QStringLiteral("reads");
        c.host = QStringLiteral("192.0.2.13");
        c.password = kPassword;
        c.caps.known = true;
        c.caps.https = true;
        {
            CameraSettingsDialog dialog(c);
            dialog.show();
            QPushButton *apply = button(&dialog, QStringLiteral("Apply to camera"));
            QVERIFY(apply);
            QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("antiFlicker")), 15000);
            // Loaded enough to see, but one read is still out: not yet.
            QVERIFY2(!apply->isEnabled(), "Apply offered before every section was read");
            QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 10000);

            QVERIFY(editSections(dialog, 3) == 3);
            apply->click();
            // The refusal has come back and been shown; the other writes are
            // still under way.
            QTRY_VERIFY_WITH_TIMEOUT(writes >= 2 && hasLabel(dialog, QStringLiteral("Invalid input")),
                                     5000);
            QVERIFY(writesDone < writes - 1);
            QVERIFY2(!apply->isEnabled(), "Apply re-enabled with writes still under way");
            QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 15000);
            QCOMPARE(writesDone, writes - 1);   // all but the refused one
            QVERIFY(!hasLabel(dialog, QStringLiteral("Saved")));
        }
        ReolinkClient::setNetworkFactory(nullptr);
    }

    /// Apply wrote every section back, changed or not: a value the form
    /// could not show exactly — not in the camera's list, or past a range
    /// with no maximum — went back as whatever the form showed instead, and
    /// rewriting the encoder restarted the stream every time. Only what was
    /// changed is written now, and a value shown is the value the camera has.
    void applyWritesOnlyWhatChanged()
    {
        QStringList written;
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            const QJsonObject entry = QJsonDocument::fromJson(request.body).array().first().toObject();
            const QString cmd = entry.value(QStringLiteral("cmd")).toString();
            if (cmd.startsWith(QLatin1String("Set"))) {
                written << cmd;
                FakeWebServer::Response r;
                r.body = QJsonDocument(QJsonArray{QJsonObject{{QStringLiteral("cmd"), cmd},
                                                              {QStringLiteral("code"), 0}}})
                             .toJson();
                return r;
            }
            return httpCamera(request);
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });
        CameraConfig c;
        c.id = QStringLiteral("only");
        c.host = QStringLiteral("192.0.2.14");
        c.password = kPassword;
        c.caps.known = true;
        c.caps.https = true;
        {
            CameraSettingsDialog dialog(c);
            dialog.show();
            QPushButton *apply = button(&dialog, QStringLiteral("Apply to camera"));
            QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("antiFlicker")), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 15000);

            // Every editor, as filled from the camera, holds what it sent.
            for (SectionEditor *e : dialog.findChildren<SectionEditor *>())
                QVERIFY2(!e->isChanged(), qPrintable(e->title()));

            apply->click();
            QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 10000);
            QVERIFY2(written.isEmpty(), qPrintable(written.join(QLatin1Char(' '))));
            QVERIFY(hasLabel(dialog, QStringLiteral("Nothing to write")));

            QCOMPARE(editSections(dialog, 1), 1);
            apply->click();
            QTRY_VERIFY_WITH_TIMEOUT(written.size() == 1 && apply->isEnabled(), 10000);
            QVERIFY2(!written.contains(QStringLiteral("SetEnc")), "the encoder was rewritten");

            // Applied again with nothing changed since: nothing more. It was
            // compared with what the camera had when the dialog opened, so a
            // section once changed was rewritten on every Apply after.
            apply->click();
            QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 10000);
            QCOMPARE(written.size(), 1);

            // And set back as it was: that is a change too, and is written.
            // Before, it matched the stale copy and was never sent.
            QCOMPARE(editSections(dialog, 1), 1);   // the same control, toggled back
            apply->click();
            QTRY_VERIFY_WITH_TIMEOUT(written.size() == 2 && apply->isEnabled(), 10000);
            QCOMPARE(written.at(1), written.at(0));
        }
        ReolinkClient::setNetworkFactory(nullptr);
    }

    /// A value the camera's own list or range does not cover is shown as it
    /// is and collected unchanged: not the list's first item, and not clamped
    /// to a maximum of 0 where the range named none.
    void editorKeepsWhatItCannotOffer()
    {
        SectionEditor editor(QStringLiteral("t"),
                             {{QStringLiteral("mode"), QStringLiteral("Mode"), {}, {}},
                              {QStringLiteral("gain"), QStringLiteral("Gain"), {}, {}},
                              {QStringLiteral("level"), QStringLiteral("Level"), {}, {}},
                              {QStringLiteral("flag"), QStringLiteral("Flag"), {}, {}}});
        const QJsonObject value{{QStringLiteral("mode"), 7},
                                {QStringLiteral("gain"), 500},
                                {QStringLiteral("level"), -5},
                                {QStringLiteral("flag"), true}};
        const QJsonObject range{
            {QStringLiteral("mode"), QJsonArray{1, 2, 3}},
            {QStringLiteral("gain"), QJsonObject{{QStringLiteral("min"), 0}}},
            {QStringLiteral("level"), QJsonObject{{QStringLiteral("min"), 0},
                                                  {QStringLiteral("max"), 10}}},
            // A true/false the camera offers with a list of choices.
            {QStringLiteral("flag"), QJsonArray{QStringLiteral("on"), QStringLiteral("off")}}};
        editor.populate(value, range);
        QCOMPARE(editor.collect(), value);
        QVERIFY(!editor.isChanged());
    }

    /// A network picked from the scanned list is shown with its signal,
    /// "name — strong (4/4)", and that whole text was sent as the network's
    /// name: the camera's own test refused it every time.
    void aScannedNetworkIsJoinedByItsName()
    {
        QStringList joined;
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            const QJsonObject entry = QJsonDocument::fromJson(request.body).array().first().toObject();
            const QString cmd = entry.value(QStringLiteral("cmd")).toString();
            FakeWebServer::Response r;
            if (cmd == QLatin1String("ScanWifi")) {
                const QJsonArray found{QJsonObject{{QStringLiteral("ssid"), QStringLiteral("made-up net")},
                                                   {QStringLiteral("signal"), 4}}};
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                             {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                             {QStringLiteral("value"), QJsonObject{{QStringLiteral("Wifi"), found}}}}}).toJson();
                return r;
            }
            if (cmd == QLatin1String("TestWifi") || cmd == QLatin1String("SetWifi")) {
                joined << entry.value(QStringLiteral("param")).toObject().value(QStringLiteral("Wifi"))
                              .toObject().value(QStringLiteral("ssid")).toString();
                r.body = QJsonDocument(QJsonArray{QJsonObject{{QStringLiteral("cmd"), cmd},
                                                              {QStringLiteral("code"), 0}}}).toJson();
                return r;
            }
            return httpCamera(request);
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });
        CameraConfig c;
        c.id = QStringLiteral("wifi");
        c.host = QStringLiteral("192.0.2.16");
        c.password = kPassword;
        c.caps.known = true;
        c.caps.https = true;
        {
            CameraSettingsDialog dialog(c);
            dialog.show();
            QPushButton *scan = button(&dialog, QStringLiteral("Scan"));
            QVERIFY(scan);
            QTRY_VERIFY_WITH_TIMEOUT(scan->isEnabled(), 15000);
            scan->click();
            QComboBox *networks = nullptr;
            QTRY_VERIFY_WITH_TIMEOUT((networks = [&dialog]() -> QComboBox * {
                for (QComboBox *box : dialog.findChildren<QComboBox *>())
                    if (box->isEditable() && box->findData(QStringLiteral("made-up net")) >= 0)
                        return box;
                return nullptr;
            }()), 10000);
            networks->setCurrentIndex(networks->findData(QStringLiteral("made-up net")));
            QVERIFY(networks->currentText() != QLatin1String("made-up net"));   // the label, with its signal
            for (QLineEdit *edit : dialog.findChildren<QLineEdit *>())
                if (edit->echoMode() == QLineEdit::Password)
                    edit->setText(QStringLiteral("made-up-Wifi1"));
            QTimer person;
            connect(&person, &QTimer::timeout, &dialog, [&] {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                    for (QAbstractButton *b : box->buttons())
                        if (b->text().remove(QLatin1Char('&')) == QLatin1String("Join"))
                            b->click();
                }
            });
            person.start(30);
            button(&dialog, QStringLiteral("Join network"))->click();
            QTRY_COMPARE_WITH_TIMEOUT(joined.size(), 2, 10000);   // TestWifi, then SetWifi
            person.stop();
            QCOMPARE(joined, QStringList({QStringLiteral("made-up net"), QStringLiteral("made-up net")}));

            // Typed by hand, a hidden network's name is sent as typed.
            joined.clear();
            networks->setEditText(QStringLiteral("hidden one"));
            person.start(30);
            QTRY_VERIFY_WITH_TIMEOUT(button(&dialog, QStringLiteral("Join network"))->isEnabled(), 15000);
            button(&dialog, QStringLiteral("Join network"))->click();
            QTRY_COMPARE_WITH_TIMEOUT(joined.size(), 2, 10000);
            person.stop();
            QCOMPARE(joined, QStringList({QStringLiteral("hidden one"), QStringLiteral("hidden one")}));
        }
        ReolinkClient::setNetworkFactory(nullptr);
    }

    /// Two small ways the dialog changed what it never meant to. A
    /// sensitivity cell was free text read back with toInt(), so a typo went
    /// to the camera as 0; it is a number field now. And a schedule that is
    /// not a week of hours was shown as "every hour" and written back so; it
    /// is left as it is now, and the dialog says why.
    void sensitivityAndScheduleAreNotGuessed()
    {
        QList<QJsonObject> writes;
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            const QJsonObject entry = QJsonDocument::fromJson(request.body).array().first().toObject();
            const QString cmd = entry.value(QStringLiteral("cmd")).toString();
            FakeWebServer::Response r;
            if (cmd == QLatin1String("GetRecV20")) {
                const QJsonObject rec{{QStringLiteral("enable"), 1},
                                      {QStringLiteral("schedule"),
                                       QJsonObject{{QStringLiteral("channel"), 0},
                                                   {QStringLiteral("table"), QString(100, QLatin1Char('0'))}}}};
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                             {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                             {QStringLiteral("value"), QJsonObject{{QStringLiteral("Rec"), rec}}}}})
                             .toJson();
                return r;
            }
            if (cmd.startsWith(QLatin1String("Set"))) {
                writes << entry;
                r.body = QJsonDocument(QJsonArray{QJsonObject{{QStringLiteral("cmd"), cmd},
                                                              {QStringLiteral("code"), 0}}})
                             .toJson();
                return r;
            }
            return httpCamera(request);
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });
        CameraConfig c;
        c.id = QStringLiteral("small");
        c.host = QStringLiteral("192.0.2.15");
        c.password = kPassword;
        c.caps.known = true;
        c.caps.https = true;
        {
            CameraSettingsDialog dialog(c);
            dialog.show();
            QPushButton *apply = button(&dialog, QStringLiteral("Apply to camera"));
            QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("antiFlicker")), 15000);
            QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 15000);

            // The sensitivity: a number field, holding what the camera said.
            QTableWidget *bands = nullptr;
            for (QTableWidget *t : dialog.findChildren<QTableWidget *>())
                if (t->columnCount() == 3 && t->horizontalHeaderItem(2) &&
                    t->horizontalHeaderItem(2)->text() == QLatin1String("Sensitivity"))
                    bands = t;
            QVERIFY(bands);
            QTRY_VERIFY_WITH_TIMEOUT(bands->rowCount() > 0, 5000);
            auto *spin = qobject_cast<QSpinBox *>(bands->cellWidget(0, 2));
            QVERIFY2(spin, "the sensitivity is not a number field");
            QCOMPARE(spin->value(), 10);
            spin->setValue(25);

            // The schedule: not a week of hours, so not offered for editing.
            int told = 0, editorShown = 0;
            QTimer person;
            connect(&person, &QTimer::timeout, &dialog, [&] {
                QWidget *modal = QApplication::activeModalWidget();
                if (auto *box = qobject_cast<QMessageBox *>(modal)) {
                    ++told;
                    box->button(QMessageBox::Ok)->click();
                } else if (auto *other = qobject_cast<QDialog *>(modal); other && other != &dialog) {
                    ++editorShown;
                    other->reject();
                }
            });
            person.start(30);
            button(&dialog, QStringLiteral("When to record…"))->click();
            QTRY_COMPARE_WITH_TIMEOUT(told, 1, 3000);
            QCOMPARE(editorShown, 0);
            person.stop();

            apply->click();
            QTRY_VERIFY_WITH_TIMEOUT(!writes.isEmpty() && apply->isEnabled(), 10000);
            bool sawAlarm = false;
            for (const QJsonObject &w : writes) {
                const QString cmd = w.value(QStringLiteral("cmd")).toString();
                QVERIFY2(!cmd.startsWith(QLatin1String("SetRec")), "the schedule was written");
                if (cmd == QLatin1String("SetMdAlarm")) {
                    sawAlarm = true;
                    const QJsonObject md = w.value(QStringLiteral("param")).toObject()
                                               .value(QStringLiteral("MdAlarm")).toObject();
                    QJsonArray sens = md.value(QStringLiteral("newSens")).toObject()
                                          .value(QStringLiteral("sens")).toArray();
                    if (sens.isEmpty())
                        sens = md.value(QStringLiteral("sens")).toArray();
                    QCOMPARE(sens.first().toObject().value(QStringLiteral("sensitivity")).toInt(), 25);
                }
            }
            QVERIFY(sawAlarm);
        }
        ReolinkClient::setNetworkFactory(nullptr);
    }

    /// A failure brings back the buttons that were waiting for an answer,
    /// and only those. Every one used to come back after any failure: Restart
    /// while the camera was restarting, the firmware buttons in the middle of
    /// a flash.
    void aFailureRestoresOnlyWhatWasWaiting()
    {
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            const QString cmd = QJsonDocument::fromJson(request.body).array().first().toObject()
                                    .value(QStringLiteral("cmd")).toString();
            if (cmd == QLatin1String("Reboot")) {
                FakeWebServer::Response r;
                r.body = QJsonDocument(QJsonArray{QJsonObject{{QStringLiteral("cmd"), cmd},
                                                              {QStringLiteral("code"), 0}}})
                             .toJson();
                return r;
            }
            return httpCamera(request);
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });
        CameraConfig c;
        c.id = QStringLiteral("restart");
        c.host = QStringLiteral("192.0.2.16");
        c.password = kPassword;
        c.caps.known = true;
        c.caps.https = true;
        {
            CameraSettingsDialog dialog(c);
            dialog.show();
            QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("antiFlicker")), 15000);
            QPushButton *restart = button(&dialog, QStringLiteral("Restart the camera"));
            QVERIFY(restart && restart->isEnabled());

            QTimer person;
            connect(&person, &QTimer::timeout, &dialog, [] {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                    for (QAbstractButton *b : box->buttons())
                        if (b->text() == QLatin1String("Restart"))
                            b->click();
            });
            ReolinkClient *client = dialog.findChild<ReolinkClient *>();
            QVERIFY(client);
            person.start(30);
            restart->click();
            // A read fails while the restart is on its way: the waiting
            // buttons come back, Restart among them. On a busy machine the
            // dialog's first reads were still answering at this point.
            emit client->failed(QStringLiteral("Camera reported error 0."));
            QTRY_VERIFY_WITH_TIMEOUT(hasLabel(dialog, QStringLiteral("Restarting")), 5000);
            person.stop();
            QVERIFY(!restart->isEnabled());   // off again once the camera has said yes

            // Something else fails meanwhile — a read, as the camera goes down.
            emit client->failed(QStringLiteral("Cannot reach 192.0.2.16"));
            QVERIFY2(!restart->isEnabled(), "Restart came back while the camera was restarting");
        }
        ReolinkClient::setNetworkFactory(nullptr);
    }

    /// An online update the camera turns down gives its firmware buttons
    /// back. They were switched off with a plain "off", outside the set a
    /// failure restores, and stayed off until the dialog was reopened.
    void refusedUpdateGivesTheButtonsBack()
    {
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            const QString cmd = QJsonDocument::fromJson(request.body).array().first().toObject()
                                    .value(QStringLiteral("cmd")).toString();
            FakeWebServer::Response r;
            if (cmd == QLatin1String("CheckFirmware")) {
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                             {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0},
                             {QStringLiteral("value"), QJsonObject{{QStringLiteral("newFirmware"),
                                                                    QStringLiteral("v3.1.0.9999")}}}}})
                             .toJson();
                return r;
            }
            if (cmd == QLatin1String("UpgradeOnline")) {
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                             {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 1},
                             {QStringLiteral("error"), QJsonObject{{QStringLiteral("rspCode"), -17}}}}})
                             .toJson();
                return r;
            }
            return httpCamera(request);
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });
        CameraConfig c;
        c.id = QStringLiteral("update");
        c.host = QStringLiteral("192.0.2.17");
        c.password = kPassword;
        c.caps.known = true;
        c.caps.https = true;
        {
            CameraSettingsDialog dialog(c);
            dialog.show();
            QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("antiFlicker")), 15000);
            QPushButton *check = button(&dialog, QStringLiteral("Check for updates"));
            QPushButton *install = button(&dialog, QStringLiteral("Install update"));
            QPushButton *fromFile = button(&dialog, QStringLiteral("Install from file…"));
            QVERIFY(check && install && fromFile);
            QTRY_VERIFY_WITH_TIMEOUT(fromFile->isEnabled(), 5000);
            check->click();
            QTRY_VERIFY_WITH_TIMEOUT(install->isEnabled(), 5000);

            QTimer person;
            connect(&person, &QTimer::timeout, &dialog, [] {
                if (auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                    for (QAbstractButton *b : box->buttons())
                        if (b->text() == QLatin1String("Install"))
                            b->click();
            });
            person.start(30);
            install->click();
            person.stop();
            // Refused: the reason is shown, and the buttons are back.
            QTRY_VERIFY_WITH_TIMEOUT(check->isEnabled(), 5000);
            QVERIFY(install->isEnabled());
            QVERIFY(fromFile->isEnabled());
        }
        ReolinkClient::setNetworkFactory(nullptr);
    }

    void applyReportsWhatHappened_data()
    {
        QTest::addColumn<int>("rspCode");
        QTest::addColumn<int>("refused");   // how many writes, 0 = all
        QTest::addColumn<QString>("status");
        QTest::addColumn<QString>("notStatus");
        QTest::newRow("one refused") << -4 << 1 << QString() << QStringLiteral("Saved");
        QTest::newRow("one unsupported") << -9 << 1 << QStringLiteral("Saved") << QString();
        QTest::newRow("all unsupported") << -9 << 0 << QStringLiteral("Nothing to write") << QStringLiteral("Saved");
    }

    void applyReportsWhatHappened()
    {
        QFETCH(int, rspCode);
        QFETCH(int, refused);
        QFETCH(QString, status);
        QFETCH(QString, notStatus);

        int writes = 0;
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            const QString cmd = QJsonDocument::fromJson(request.body).array().first().toObject()
                                    .value(QStringLiteral("cmd")).toString();
            if (!cmd.startsWith(QLatin1String("Set")))
                return httpCamera(request);
            ++writes;
            FakeWebServer::Response r;
            r.body = (refused == 0 || writes <= refused)
                         ? QJsonDocument(QJsonArray{QJsonObject{
                               {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 1},
                               {QStringLiteral("error"), QJsonObject{{QStringLiteral("rspCode"), rspCode}}}}})
                               .toJson()
                         : QJsonDocument(QJsonArray{QJsonObject{
                               {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 0}}})
                               .toJson();
            return r;
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });

        CameraConfig c;
        c.id = QStringLiteral("writes");
        c.host = QStringLiteral("192.0.2.12");
        c.password = kPassword;
        c.caps.known = true;
        c.caps.https = true;
        c.caps.rtsp = true;
        c.caps.onvif = true;
        c.caps.baichuan = true;
        {
            CameraSettingsDialog dialog(c);
            dialog.show();
            QTRY_VERIFY_WITH_TIMEOUT(editorWith(dialog, QStringLiteral("antiFlicker")), 15000);
            QPushButton *apply = button(&dialog, QStringLiteral("Apply to camera"));
            QVERIFY(apply);
            QTRY_VERIFY_WITH_TIMEOUT(apply->isEnabled(), 15000);
            QVERIFY(editSections(dialog, 3) == 3);
            apply->click();
            QTRY_VERIFY_WITH_TIMEOUT(writes >= 2 && apply->isEnabled(), 15000);
            // The rest of the writes come in after a refusal has enabled it.
            int settled = -1;
            while (settled != writes) {
                settled = writes;
                QTest::qWait(1000);
            }
            QVERIFY(apply->isEnabled());
            if (!status.isEmpty())
                QVERIFY(hasLabel(dialog, status));
            if (!notStatus.isEmpty())
                QVERIFY(!hasLabel(dialog, notStatus));
        }
        ReolinkClient::setNetworkFactory(nullptr);
    }

    /// Firmware that has only the older commands still gets asked them.
    void olderFirmwareGetsTheOlderCommands()
    {
        QStringList asked;
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            const QString cmd = QJsonDocument::fromJson(request.body).array().first().toObject()
                                    .value(QStringLiteral("cmd")).toString();
            asked << cmd;
            if (cmd.endsWith(QLatin1String("V20"))) {
                FakeWebServer::Response r;
                r.body = QJsonDocument(QJsonArray{QJsonObject{
                             {QStringLiteral("cmd"), cmd}, {QStringLiteral("code"), 1},
                             {QStringLiteral("error"), QJsonObject{{QStringLiteral("rspCode"), -9}}}}})
                             .toJson();
                return r;
            }
            return httpCamera(request);
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });
        CameraConfig c;
        c.id = QStringLiteral("old");
        c.host = QStringLiteral("192.0.2.11");
        c.password = kPassword;
        {
            CameraSettingsDialog dialog(c);
            dialog.show();
            QTRY_VERIFY_WITH_TIMEOUT(asked.contains(QStringLiteral("GetEmail")) &&
                                         asked.contains(QStringLiteral("GetPush")) &&
                                         asked.contains(QStringLiteral("GetFtp")) &&
                                         asked.contains(QStringLiteral("GetRec")),
                                     15000);
            // … and only after their newer forms said no.
            QVERIFY(asked.indexOf(QStringLiteral("GetPushV20")) < asked.indexOf(QStringLiteral("GetPush")));
        }
        ReolinkClient::setNetworkFactory(nullptr);
    }

    /// A download lands whole under the chosen name, or leaves nothing behind
    /// — and never costs a file that was there before. It used to write
    /// straight to the chosen name, so a camera that went quiet mid-file left a
    /// truncated recording that looked complete, and waited on it for ever.
    void playbackDownload()
    {
        QByteArray payload;
        payload.reserve(200000);
        for (int i = 0; i < 200000; ++i)
            payload.append(char(i * 31));

        int delayMs = 0;
        int stallAfter = -1;
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            FakeWebServer::Response r;
            if (request.query.queryItemValue(QStringLiteral("cmd"))
                == QLatin1String("Download")) {
                r.contentType = "application/octet-stream";
                r.body = payload;
                r.delayMs = delayMs;
                r.stallAfterBytes = stallAfter;
                return r;
            }
            return httpCamera(request);
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });

        CameraConfig c;
        c.id = QStringLiteral("e1zoom");
        c.host = QStringLiteral("192.0.2.10");
        c.password = kPassword;
        Recording recording;
        recording.name = QStringLiteral("recording.ts");

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto write = [](const QString &path, const QByteArray &data) {
            QFile f(path);
            return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
        };
        const auto read = [](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        const auto files = [&dir] { return QDir(dir.path()).entryList(QDir::Files, QDir::Name); };

        // Something of the person's own that only shares the name's start.
        const QString theirs = dir.filePath(QStringLiteral("recording.ts.part"));
        QVERIFY(write(theirs, "a browser's half download"));

        {   // Whole, under the chosen name, replacing an older file there.
            const QString target = dir.filePath(recording.name);
            QVERIFY(write(target, "last week's copy"));
            PlaybackBrowser dialog(c);
            dialog.downloadTo(recording, target);
            QTRY_COMPARE_WITH_TIMEOUT(read(target).size(), payload.size(), 15000);
            QCOMPARE(read(target), payload);
            QTRY_COMPARE_WITH_TIMEOUT(files(), (QStringList{QStringLiteral("recording.ts"),
                                                             QStringLiteral("recording.ts.part")}),
                                      5000);
        }

        // Each of these fails; the file already under the name survives it,
        // and nothing half-written is left beside it.
        HttpApiLink::setRequestTimeout(300);
        const QString kept = dir.filePath(QStringLiteral("kept.ts"));
        QVERIFY(write(kept, "the one already here"));
        const QStringList expected{QStringLiteral("kept.ts"), QStringLiteral("recording.ts"),
                                   QStringLiteral("recording.ts.part")};

        {   // The camera sends part of the file and then goes quiet.
            stallAfter = 50000;
            PlaybackBrowser dialog(c);
            QLabel *status = nullptr;
            dialog.downloadTo(recording, kept);
            QTRY_VERIFY_WITH_TIMEOUT(
                [&] {
                    for (QLabel *l : dialog.findChildren<QLabel *>())
                        if (l->text().startsWith(QLatin1String("Download failed")))
                            return (status = l) != nullptr;
                    return false;
                }(),
                10000);
            QCOMPARE(read(kept), QByteArray("the one already here"));
            QCOMPARE(files(), expected);
        }

        {   // The camera never starts.
            stallAfter = -1;
            delayMs = 5000;
            PlaybackBrowser dialog(c);
            dialog.downloadTo(recording, kept);
            QTest::qWait(1500);
            QCOMPARE(read(kept), QByteArray("the one already here"));
            QCOMPARE(files(), expected);
        }

        {   // Closed part-way.
            stallAfter = 50000;
            delayMs = 0;
            PlaybackBrowser dialog(c);
            dialog.downloadTo(recording, kept);
            QTest::qWait(100);
            dialog.reject();
            QCOMPARE(read(kept), QByteArray("the one already here"));
            QCOMPARE(files(), expected);
        }

        QCOMPARE(read(theirs), QByteArray("a browser's half download"));
    }

    /// One question at a time: with Search free again while an answer was
    /// still out, a late one filled the list with the wrong period. And what a
    /// refusal says holds no token, saves nothing and costs no file.
    void playbackAsksOneThingAtATime()
    {
        int status = 503;
        int expired = 0;
        QByteArray body = "refused";
        QByteArray type = "text/html";
        QStringList asked;
        FakeWebServer server([&](const FakeWebServer::Request &request) {
            FakeWebServer::Response r;
            const QString cmd = request.query.queryItemValue(QStringLiteral("cmd"));
            asked << cmd;
            if (request.method == "GET") {
                r.status = expired-- > 0 ? 401 : status;
                r.body = body;
                r.contentType = type;
                r.delayMs = cmd == QLatin1String("Playback") ? 500 : 0;
                return r;
            }
            if (cmd != QLatin1String("Search"))
                return httpCamera(request);
            r.body = R"([{"cmd":"Search","code":0,"value":{"SearchResult":{"channel":0,)"
                     R"("Status":[{"year":2026,"mon":12,"table":"1000000000000000000000000000000"}],)"
                     R"("File":[{"name":"a.mp4","size":"2097152","type":"main"},{"name":"b.mp4","size":"5","type":"main"}]}}}])";
            return r;
        });
        ReolinkClient::setNetworkFactory(
            [&server](QObject *owner) { return new RedirectingNetwork(server.port(), owner); });
        CameraConfig c;
        c.id = QStringLiteral("e1zoom");
        c.host = QStringLiteral("192.0.2.10");
        c.password = kPassword;
        PlaybackBrowser dialog(c);
        dialog.show();
        auto *table = dialog.findChild<QTableWidget *>();
        QPushButton *search = button(&dialog, QStringLiteral("Search"));
        QPushButton *play = button(&dialog, QStringLiteral("Play"));
        QPushButton *download = button(&dialog, QStringLiteral("Download…"));
        const auto says = [&dialog](const QString &what) {
            for (QLabel *l : dialog.findChildren<QLabel *>())
                if (l->text().contains(what))
                    return !l->text().contains(QLatin1String("token"));
            return false;
        };

        search->click();
        QVERIFY(!search->isEnabled());
        QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 2, 10000);
        QVERIFY(search->isEnabled() && play->isEnabled() && download->isEnabled());
        QVERIFY(table->item(0, 2)->text().contains(QLatin1Char('2')));   // its size

        play->click();
        QVERIFY(!search->isEnabled() && !play->isEnabled());
        table->selectRow(1);
        QVERIFY(!play->isEnabled());
        emit table->cellDoubleClicked(1, 0);
        QTRY_VERIFY_WITH_TIMEOUT(says(QStringLiteral("503")), 10000);
        QVERIFY(search->isEnabled() && play->isEnabled());
        QCOMPARE(asked.count(QStringLiteral("Playback")), 1);

        QTemporaryDir dir;
        const QString target = dir.filePath(QStringLiteral("kept.mp4"));
        const auto kept = [&target] {
            QFile f(target);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        {
            QFile f(target);
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write("older") == 5);
        }
        Recording recording;
        recording.name = QStringLiteral("a.mp4");
        dialog.downloadTo(recording, target);
        QVERIFY(!download->isEnabled());
        QTRY_VERIFY_WITH_TIMEOUT(says(QStringLiteral("Download failed: HTTP 503")), 10000);
        QVERIFY(download->isEnabled());

        // Refused under a 200: not a recording to be saved.
        status = 200;
        type = "application/json";
        body = R"([{"cmd":"Download","code":1,"error":{"rspCode":-17}}])";
        dialog.downloadTo(recording, target);
        QTRY_VERIFY_WITH_TIMEOUT(
            says(QStringLiteral("Download failed: ") + ReolinkClient::describeError(-17)), 10000);
        QCOMPARE(kept(), QByteArray("older"));

        // A session that has run out costs a login, not the download.
        type = "video/mp4";
        body = "the recording";
        expired = 1;
        dialog.downloadTo(recording, target);
        QTRY_VERIFY_WITH_TIMEOUT(says(QStringLiteral("Saved to")), 10000);
        QCOMPARE(kept(), QByteArray("the recording"));
        QCOMPARE(asked.count(QStringLiteral("Login")), 2);
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files).size(), 1);
    }

    /// Whatever a test changed of what every client shares goes back, whether
    /// the test passed or not.
    void cleanup()
    {
        HttpApiLink::setRequestTimeout(60000);
        ReolinkClient::setNetworkFactory(nullptr);
    }

private:
    QTemporaryDir m_dir;

    static CameraConfig e1Pro(quint16 port)
    {
        CameraConfig c;
        c.id = QStringLiteral("e1pro");
        c.name = QStringLiteral("Living room");
        c.host = QStringLiteral("127.0.0.1");
        c.password = kPassword;
        c.baichuanPort = port;
        c.caps.known = true;
        c.caps.rtsp = true;
        c.caps.onvif = true;
        c.caps.baichuan = true;
        return c;
    }

    /// The Picture page's first slider. The page is built by hand, not from
    /// a generated form, so it is found by what it is.
    static QSlider *brightness(const QWidget &in)
    {
        const QList<QSlider *> sliders = in.findChildren<QSlider *>();
        return sliders.isEmpty() ? nullptr : sliders.first();
    }

    /// Everything the camera has, filled in.
    static void waitUntilLoaded(const QWidget &in)
    {
        QTRY_VERIFY_WITH_TIMEOUT(brightness(in) && brightness(in)->value() == 128, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(editorWith(in, QStringLiteral("antiFlicker")), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(editorWith(in, QStringLiteral("osdChannel")), 15000);
        QTest::qWait(1000);   // the last of the sections
    }

    static bool hasLabel(const QWidget &in, const QString &text)
    {
        for (QLabel *l : in.findChildren<QLabel *>())
            if (l->text().contains(text))
                return true;
        return false;
    }

    /// Changes one control in each of `sections` generated sections, as a
    /// person would before pressing Apply: only what was changed is written.
    static int editSections(QWidget &in, int sections)
    {
        int edited = 0;
        for (SectionEditor *e : in.findChildren<SectionEditor *>()) {
            if (edited >= sections || !e->hasAnything())
                continue;
            if (auto *check = e->findChild<QCheckBox *>()) {
                check->toggle();
                ++edited;
            } else if (auto *spin = e->findChild<QSpinBox *>()) {
                spin->setValue(spin->value() == spin->minimum() ? spin->value() + 1
                                                                : spin->value() - 1);
                ++edited;
            }
        }
        return edited;
    }

    static SectionEditor *editorWith(const QWidget &in, const QString &key)
    {
        for (SectionEditor *e : in.findChildren<SectionEditor *>())
            if (e->hasAnything() && e->collect().contains(key))
                return e;
        return nullptr;
    }
};

QTEST_MAIN(TestDialogs)
#include "tst_dialogs.moc"
