#include <QtTest>

#include "audio.h"
#include "demo.h"
#include "media.h"

// What pactl lists for a laptop with headphones out, a Bluetooth headset
// and a sink's monitor.
static const QByteArray Sinks = R"([
 {"index":48,"name":"alsa_output.analog-stereo","description":"Built-in  Speakers","mute":false,
  "volume":{"front-left":{"value":26214,"value_percent":"40%"},"front-right":{"value":26214,"value_percent":"40%"}},
  "ports":[{"name":"analog-output-speaker","availability":"available"},
           {"name":"analog-output-headphones","availability":"not available"}]},
 {"index":54,"name":"alsa_output.hdmi-stereo","description":"HDMI Output","mute":false,"volume":{},
  "ports":[{"name":"hdmi-output-0","availability":"not available"}]},
 {"index":71,"name":"bluez_output.buds","description":"","properties":{"device.description":"Tide Buds"},"mute":true,
  "volume":{"mono":{"value":42598,"value_percent":"65%"}},"ports":[]}
])";

static const QByteArray Sources = R"([
 {"index":61,"name":"alsa_input.analog-stereo","description":"Built-in Microphone","monitor_of_sink":"n/a",
  "volume":{"front-left":{"value_percent":"60%"}},"ports":[]},
 {"index":62,"name":"alsa_output.analog-stereo.monitor","description":"Monitor of Built-in Speakers",
  "monitor_of_sink":"alsa_output.analog-stereo","ports":[]},
 {"index":63,"name":"easyeffects_source","description":"Easy Effects","properties":{"device.class":"monitor"},"ports":[]}
])";

class SystemTests : public QObject {
    Q_OBJECT

private slots:
    void outputsThatCanBeHeardAreListed() {
        const QList<Audio::Device> sinks = Audio::read(Sinks, "bluez_output.buds\n", false);
        QCOMPARE(sinks.size(), 2);
        QCOMPARE(sinks[0].index, 48);
        QCOMPARE(sinks[0].description, QString("Built-in Speakers"));
        QCOMPARE(sinks[0].volume, 40);
        QVERIFY(!sinks[0].isDefault);
        QCOMPARE(sinks[1].description, QString("Tide Buds"));
        QCOMPARE(sinks[1].volume, 65);
        QVERIFY(sinks[1].muted);
        QVERIFY(sinks[1].isDefault);
        QVERIFY(Audio::read("not json", QString(), false).isEmpty());
    }

    void inputsLeaveMonitorsOut() {
        const QList<Audio::Device> sources = Audio::read(Sources, "alsa_input.analog-stereo", true);
        QCOMPARE(sources.size(), 1);
        QCOMPARE(sources[0].name, QString("alsa_input.analog-stereo"));
        QVERIFY(sources[0].isDefault);
        // The demo's are read alike.
        QCOMPARE(Audio::read(Demo::output("pactl", {"-f", "json", "list", "sinks"}), "alsa_output.pci-0000_00_1f.3.analog-stereo", false).size(), 3);
        QCOMPARE(Audio::read(Demo::output("pactl", {"-f", "json", "list", "sources"}), QString(), true).size(), 2);
    }

    void theVolumeIsReadInAnyLanguage() {
        QCOMPARE(Audio::readVolume("Volume: front-left: 26214 /  40% / -23.88 dB,   front-right: 26214 /  40% / -23.88 dB"),
                 std::optional<int>(40));
        QCOMPARE(Audio::readVolume("Lautstärke: front-left: 65536 / 100% / 0,00 dB"), std::optional<int>(100));
        QVERIFY(!Audio::readVolume("Connection failure"));
    }

    void aQueryCanSetTheVolume_data() {
        QTest::addColumn<QString>("query");
        QTest::addColumn<int>("amount");
        QTest::addColumn<bool>("relative");
        QTest::newRow("set") << "vol 40" << 40 << false;
        QTest::newRow("percent") << "volume 75%" << 75 << false;
        QTest::newRow("up") << "vol +10" << 10 << true;
        QTest::newRow("down") << "Vol -5" << -5 << true;
        QTest::newRow("silent") << "vol 0" << 0 << false;
    }
    void aQueryCanSetTheVolume() {
        QFETCH(QString, query);
        QFETCH(int, amount);
        QFETCH(bool, relative);
        const auto change = Audio::parseVolume(query);
        QVERIFY2(change, qPrintable(query));
        QCOMPARE(change->amount, amount);
        QCOMPARE(change->relative, relative);
    }

    void otherQueriesSetNothing() {
        for (const char *query : {"vol", "vol 101", "volume up", "volvo 40", "vol 40 db"})
            QVERIFY2(!Audio::parseVolume(QString::fromLatin1(query)), query);
    }

    void thePlayerPlayingIsTheOneMeant() {
        MediaPlayers media;
        QVERIFY(!media.current());
        QVERIFY(!media.send("PlayPause"));
        QSignalSpy changed(&media, &MediaPlayers::changed);
        media.setPlayers(Demo::players());
        QCOMPARE(changed.size(), 1);
        QCOMPARE(media.current()->identity, QString("Tide Radio"));
        QCOMPARE(MediaPlayers::nowPlaying(*media.current()), QString("Harbour Lights · The Low Tides"));
        QVERIFY(media.send("Next"));
        QCOMPARE(media.sent(), QStringList{"org.mpris.MediaPlayer2.tideradio Next"});

        // With none playing, the last to change.
        QList<MediaPlayers::Player> paused = Demo::players();
        paused[0].status = "Paused";
        paused[0].changed = 1;
        paused[1].changed = 5;
        media.setPlayers(paused);
        QCOMPARE(media.current()->identity, QString("Chromium"));
        QCOMPARE(MediaPlayers::nowPlaying(*media.current()), QString("Knots for Beginners"));
    }

    void metadataIsReadAsMprisGivesIt() {
        MediaPlayers::Player player;
        player.service = "org.mpris.MediaPlayer2.spotify";
        MediaPlayers::readMetadata({{"xesam:title", "  Sea   Shanty "},
                                    {"xesam:artist", QStringList{"Ada", "Grace"}},
                                    {"xesam:album", "Tides"}},
                                   &player);
        QCOMPARE(player.title, QString("Sea Shanty"));
        QCOMPARE(player.artist, QString("Ada, Grace"));
        QCOMPARE(player.album, QString("Tides"));
        // A player with nothing to say is named by its bus name.
        MediaPlayers::Player quiet;
        quiet.service = "org.mpris.MediaPlayer2.vlc.instance77";
        QCOMPARE(MediaPlayers::nowPlaying(quiet), QString("Vlc"));
    }
};

QTEST_GUILESS_MAIN(SystemTests)
#include "system_tests.moc"
