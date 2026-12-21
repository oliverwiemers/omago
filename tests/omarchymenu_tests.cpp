// omacast's tests/omarchy-menu.test.js and tests/menu-compatibility.test.js,
// ported, and the live source around them.
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "omarchymenu.h"
#include "rootsearch.h"
#include "support.h"

namespace {

const QByteArray sample = R"({
  // comment line
  "system": {"icon":"x","label":"System","aliases":["power-menu"]},
  "system.lock": {"icon":"l","label":"Lock","action":"omarchy-system-lock"},
  "system.suspend": {"label":"Suspend","when":"false","action":"systemctl suspend"},
  "style": {"label":"Style"},
  "style.font": {"label":"Font","provider":"fonts"},
  "link.to-style": {"label":"Go Style","target":"style"},
  "trigger.clip": {"label":"Clipboard","action":"omarchy-shell shell summon omarchy.clipboard"},
})";

QHash<QString, OmarchyMenu::Item> byId(const QList<OmarchyMenu::Item> &items) {
    QHash<QString, OmarchyMenu::Item> out;
    for (const OmarchyMenu::Item &item : items)
        out.insert(item.id, item);
    return out;
}

QByteArray fixture(const QString &version) {
    return Support::read(QStringLiteral(OMAGO_TESTS_DIR) + "/fixtures/omarchy-menu-v" + version + ".jsonc");
}

QString bash(const QString &script, const QProcessEnvironment &environment = QProcessEnvironment::systemEnvironment()) {
    QProcess process;
    process.setProcessEnvironment(environment);
    process.start("bash", {"-c", script});
    process.waitForFinished(10000);
    return QString::fromUtf8(process.readAllStandardOutput());
}

QStringList ids(const QList<RootSearch::Candidate> &rows) {
    QStringList out;
    for (const RootSearch::Candidate &row : rows)
        out << row.id;
    return out;
}

const RootSearch::Candidate *find(const QList<RootSearch::Candidate> &candidates, const QString &id) {
    for (const RootSearch::Candidate &c : candidates)
        if (c.id == id)
            return &c;
    return nullptr;
}

} // namespace

class OmarchyMenuTests : public QObject {
    Q_OBJECT

private slots:
    void parsesJsoncWithCommentsAndTrailingCommas() {
        const OmarchyMenu::Parsed parsed = OmarchyMenu::parse(sample);
        QCOMPARE(parsed.error, QString());
        const auto items = byId(parsed.items);
        QCOMPARE(items["system"].kind, QString("menu"));
        QCOMPARE(items["system.lock"].kind, QString("action"));
        QCOMPARE(items["system.lock"].parent, QString("system"));
        QCOMPARE(items["link.to-style"].kind, QString("link"));
        QCOMPARE(items["system"].aliases, QStringList{"power-menu"});
    }

    void keepsTheOrderTheFileListsItemsIn() {
        const OmarchyMenu::Parsed parsed = OmarchyMenu::parse(R"({"items": {"zeta": {}, "alpha": {}, "mid.dle": {"label": "x"}}})");
        QStringList order;
        for (const OmarchyMenu::Item &item : parsed.items)
            order << item.id;
        QCOMPARE(order, (QStringList{"zeta", "alpha", "mid.dle"}));
        QCOMPARE(byId(parsed.items)["zeta"].label, QString("zeta"));
    }

    void anUnreadableFileYieldsNoItemsAndAnError() {
        const OmarchyMenu::Parsed parsed = OmarchyMenu::parse("{nope");
        QVERIFY(parsed.items.isEmpty());
        QVERIFY(!parsed.error.isEmpty());
        QVERIFY(OmarchyMenu::parse("// only a comment\n").error.isEmpty());
    }

    void userItemsOverrideFieldsAndAppendNewIds() {
        const auto defaults = OmarchyMenu::parse(sample).items;
        const auto user = OmarchyMenu::parse(R"({"system.lock":{"label":"Lock Screen"},"personal":{"label":"Personal"},"personal.notes":{"label":"Notes","action":"obsidian"}})").items;
        const OmarchyMenu::Tree tree = OmarchyMenu::buildTree(defaults, user);
        QCOMPARE(tree.items["system.lock"].label, QString("Lock Screen"));
        QCOMPARE(tree.items["system.lock"].action, QString("omarchy-system-lock"));
        QCOMPARE(tree.items["system.lock"].kind, QString("action"));
        QCOMPARE(tree.children["root"], (QStringList{"system", "style", "link.to-style", "trigger.clip", "personal"}));
        QCOMPARE(tree.children["personal"], QStringList{"personal.notes"});
    }

    void breadcrumbsAndVisibilityFollowTheParentChain() {
        const OmarchyMenu::Tree tree = OmarchyMenu::buildTree(OmarchyMenu::parse(sample).items, {});
        QCOMPARE(OmarchyMenu::breadcrumb(tree, "system.lock"), QStringList{"System"});
        QCOMPARE(OmarchyMenu::breadcrumb(tree, "system"), QStringList());
        OmarchyMenu::Guards guards;
        guards.when.insert("system", false);
        QVERIFY(!OmarchyMenu::isVisible(tree, guards, "system.lock"));
        QVERIFY(OmarchyMenu::isVisible(tree, {}, "system.lock"));
    }

    void theGuardScriptRunsInBashAndReportsEachGuard() {
        const OmarchyMenu::Tree tree = OmarchyMenu::buildTree(OmarchyMenu::parse(sample).items, {});
        const QString output = bash(OmarchyMenu::guardScript(tree));
        const OmarchyMenu::Guards guards = OmarchyMenu::parseGuardOutput(output);
        QCOMPARE(guards.when.size(), 1);
        QCOMPARE(guards.when.value("system.suspend", true), false);
        QCOMPARE(OmarchyMenu::guardKeys(tree), QStringList{"system.suspend:w"});
        QVERIFY(OmarchyMenu::guardsComplete(output, OmarchyMenu::guardKeys(tree)));
        QVERIFY(!OmarchyMenu::guardsComplete("", OmarchyMenu::guardKeys(tree)));
    }

    void providerOutputBecomesActionRowsWithQuotedCommands() {
        const auto rows = OmarchyMenu::providerItems("style.font", "fonts",
                                                     "JetBrains Mono\tJetBrains Mono\tJetBrains Mono\nIt's Font\tIt's Font\tother\n");
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].id, QString("style.font.jetbrains-mono"));
        QVERIFY(rows[0].isCurrent);
        QCOMPARE(rows[1].action, QString("omarchy-font-set 'It'\\''s Font'"));
        QCOMPARE(rows[1].parent, QString("style.font"));
        QVERIFY(OmarchyMenu::providerItems("x", "unknown", "a\n").isEmpty());
    }

    void onlyABareSummonIsRunInProcess() {
        const auto clipboard = OmarchyMenu::summonAction("omarchy-shell shell summon omarchy.clipboard");
        QVERIFY(clipboard);
        QCOMPARE(clipboard->id, QString("omarchy.clipboard"));
        QCOMPARE(clipboard->payload, QString("{}"));
        const auto picker = OmarchyMenu::summonAction(R"(omarchy-shell shell summon omarchy.image-picker '{"source":"themes"}')");
        QVERIFY(picker);
        QCOMPARE(picker->payload, QString(R"({"source":"themes"})"));
        QVERIFY(!OmarchyMenu::summonAction("omarchy-shell shell summon x; rm -rf ~"));
    }

    void translationsKeepTheEnglishLabelSearchable() {
        const auto items = OmarchyMenu::parse(sample).items;
        const QJsonObject catalog{{"system.lock", QJsonObject{{"label", "Sperren"}, {"description", "Bildschirm sperren"}}},
                                  {"style", QJsonObject{{"label", "Style"}}}};
        const auto translated = byId(OmarchyMenu::applyTranslations(items, catalog));
        QCOMPARE(translated["system.lock"].label, QString("Sperren"));
        QCOMPARE(translated["system.lock"].searchTerms, QStringList{"Lock"});
        QCOMPARE(translated["system.lock"].description, QString("Bildschirm sperren"));
        QVERIFY(translated["style"].searchTerms.isEmpty());
        const OmarchyMenu::Tree tree = OmarchyMenu::buildTree(OmarchyMenu::applyTranslations(items, catalog), {});
        const RootSearch::Candidate lock = RootSearch::menuCandidate(tree, tree.items["system.lock"], {});
        QVERIFY(lock.keywords.contains("Lock"));
    }

    void omarchysOwnGuardCompilerIsUsedWhenItWorks() {
        QTemporaryDir dir;
        const QString model = dir.filePath("MenuModel.js");
        Support::write(model, "function guardScript(items) { return 'echo ' + Object.keys(items).join(','); }\n"
                              "if (typeof module !== 'undefined') module.exports = {}\n");
        const OmarchyMenu::Tree tree = OmarchyMenu::buildTree(OmarchyMenu::parse(sample).items, {});
        QCOMPARE(OmarchyMenu::omarchyGuardScript(model, tree),
                 QString("echo system,system.lock,system.suspend,style,style.font,link.to-style,trigger.clip"));
        Support::write(model, "function guardScript(items) { throw new Error('no') }\n");
        QCOMPARE(OmarchyMenu::omarchyGuardScript(model, tree), QString());
        QCOMPARE(OmarchyMenu::omarchyGuardScript(dir.filePath("missing.js"), tree), QString());
    }

    void omarchyMenusOfEachVersionKeepNavigationAndFillTheirProviders_data() {
        QTest::addColumn<QString>("version");
        QTest::addColumn<QString>("appearance");
        QTest::newRow("4.0.0") << "4.0.0" << "style";
        QTest::newRow("4.5.0-rc2") << "4.5.0-rc2" << "appearance";
    }

    void omarchyMenusOfEachVersionKeepNavigationAndFillTheirProviders() {
        QFETCH(QString, version);
        QFETCH(QString, appearance);
        const OmarchyMenu::Parsed parsed = OmarchyMenu::parse(fixture(version));
        QCOMPARE(parsed.error, QString());
        const OmarchyMenu::Tree tree = OmarchyMenu::buildTree(parsed.items, {});
        for (const QString &id : {QString("apps"), QString("system"), appearance, QString("setup"), QString("install"),
                                  QString("remove"), QString("update")})
            QVERIFY2(tree.children["root"].contains(id), qPrintable(id));

        QHash<QString, QList<OmarchyMenu::Item>> providers;
        for (const OmarchyMenu::Item &item : parsed.items)
            if (OmarchyMenu::provider(item.provider))
                providers.insert(item.id, OmarchyMenu::providerItems(item.id, item.provider, "First\tfirst\tfirst\nSecond\tsecond\tfirst\n"));
        QVERIFY(providers.contains(appearance + ".font"));
        if (version == "4.5.0-rc2")
            QVERIFY(providers.contains("update.kernel"));

        const QList<RootSearch::Candidate> candidates = RootSearch::menuCandidates(tree, {}, providers);
        RootSearch::Context context;
        context.nowMs = QDateTime::currentMSecsSinceEpoch();
        for (auto it = providers.constBegin(); it != providers.constEnd(); ++it) {
            const auto sections = RootSearch::submenuSections(candidates, it.key(), QString(), context);
            QStringList shown;
            for (const auto &section : sections)
                shown += ids(section.rows);
            QStringList expected;
            for (const OmarchyMenu::Item &row : *it)
                expected << "omarchy:" + row.id;
            QCOMPARE(shown, expected);
            QVERIFY(find(candidates, "omarchy:" + it->at(0).id)->checked);
            QVERIFY(!find(candidates, "omarchy:" + it->at(1).id)->checked);
        }
        QVERIFY(std::any_of(candidates.begin(), candidates.end(),
                            [](const RootSearch::Candidate &c) { return c.title.startsWith("Nightlight"); }));
    }

    void kernelRowsObeyTheMenuGuardAndStaySearchable() {
        const OmarchyMenu::Tree tree = OmarchyMenu::buildTree(OmarchyMenu::parse(fixture("4.5.0-rc2")).items, {});
        QVERIFY(!tree.items["update.kernel"].when.isEmpty());
        const QHash<QString, QList<OmarchyMenu::Item>> providers{
            {"update.kernel", OmarchyMenu::providerItems("update.kernel", "kernels", "linux-lts\tlinux-lts\tlinux-lts\n")}};
        OmarchyMenu::Guards shown;
        shown.when.insert("update.kernel", true);
        const auto visible = RootSearch::menuCandidates(tree, shown, providers);
        const RootSearch::Candidate *lts = find(visible, "omarchy:update.kernel.linux-lts");
        QVERIFY(lts && lts->checked);
        QCOMPARE(lts->subtitle, QString("Update › Kernel"));
        OmarchyMenu::Guards hidden;
        hidden.when.insert("update.kernel", false);
        for (const RootSearch::Candidate &c : RootSearch::menuCandidates(tree, hidden, providers))
            QVERIFY(!c.menuId.startsWith("update.kernel"));
    }

    void kernelSetReceivesTheSelectedValueLiterally() {
        QTemporaryDir dir;
        const QString kernel = dir.filePath("omarchy-kernel");
        Support::write(kernel, "#!/bin/bash\ncase \"$1\" in\nget) echo linux-lts ;;\nlist) printf \"linux\\nlinux-lts\\n\" ;;\n"
                               "set) printf \"%s\\0\" \"$@\" ;;\n*) exit 1 ;;\nesac\n");
        Support::makeExecutable(kernel);
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert("PATH", dir.path() + ":" + environment.value("PATH"));
        const QString output = bash(OmarchyMenu::provider("kernels")->script, environment);
        const auto rows = OmarchyMenu::providerItems("update.kernel", "kernels", output);
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows[0].label, QString("linux"));
        QVERIFY(!rows[0].isCurrent);
        QCOMPARE(rows[0].action, QString("omarchy-kernel set 'linux'"));
        QCOMPARE(rows[1].label, QString("linux-lts"));
        QVERIFY(rows[1].isCurrent);
        const QString value = "it's $(touch " + dir.filePath("injected") + ") `id`";
        QCOMPARE(bash(OmarchyMenu::provider("kernels")->actionFor(value), environment), QString("set") + QChar(0) + value + QChar(0));
        QVERIFY(!QFileInfo::exists(dir.filePath("injected")));
        QVERIFY(OmarchyMenu::providerItems("update.kernel", "kernels", "").isEmpty());
    }

    void theSourceReadsBothFilesAndTheLanguagesCatalog() {
        QTemporaryDir dir;
        MenuSource::Files files{dir.filePath("default.jsonc"), dir.filePath("user/omarchy-menu.jsonc"),
                                dir.filePath("i18n"), dir.filePath("none.js")};
        Support::write(files.defaults, sample);
        Support::write(files.user, R"({"personal": {"label": "Personal"}})");
        Support::write(files.catalogs + "/de/menu.json", R"({"system": {"label": "System"}, "system.lock": {"label": "Sperren"}})");
        Support::FakePlatform platform;
        MenuSource source(files, &platform);
        QCOMPARE(source.problem(), QString());
        QCOMPARE(source.tree().items["system.lock"].label, QString("Lock"));
        QVERIFY(source.tree().items.contains("personal"));
        QSignalSpy changed(&source, &MenuSource::changed);
        source.setLanguage("de");
        QVERIFY(changed.count() >= 1);
        QCOMPARE(source.tree().items["system.lock"].label, QString("Sperren"));
        QCOMPARE(source.tree().items["system.lock"].searchTerms, QStringList{"Lock"});
    }

    void aMenuReadMidWriteKeepsTheRowsBefore() {
        QTemporaryDir dir;
        MenuSource::Files files{dir.filePath("default.jsonc"), dir.filePath("user.jsonc"), dir.filePath("i18n"), {}};
        Support::write(files.defaults, sample);
        Support::FakePlatform platform;
        MenuSource source(files, &platform);
        Support::write(files.defaults, "{\"system\": {\"lab");
        source.reload();
        QVERIFY(source.tree().items.contains("system.lock"));
        QVERIFY(!source.problem().isEmpty());
        Support::write(files.defaults, "");
        source.reload();
        QVERIFY(source.tree().items.contains("system.lock"));
    }

    void guardsArePublishedOnlyWhenComplete() {
        QTemporaryDir dir;
        MenuSource::Files files{dir.filePath("default.jsonc"), dir.filePath("user.jsonc"), dir.filePath("i18n"), {}};
        Support::write(files.defaults, R"({"a": {"label": "A", "when": "x"}, "b": {"label": "B", "action": "y", "checked": "z"}})");
        Support::FakePlatform platform;
        platform.holdRuns = true;
        MenuSource source(files, &platform);
        // The guards run in a login shell, and no provider is in this menu.
        QCOMPARE(platform.pending.size(), 1);
        QCOMPARE(platform.pending[0].call.arguments.value(0), QString("-lc"));
        QVERIFY(platform.pending[0].call.arguments.value(1).contains("a:w"));

        platform.answers["bash"] = {0, "a:w:0\n", {}};
        platform.answerPending();
        QVERIFY(source.guards().when.isEmpty());

        source.refresh();
        platform.answers["bash"] = {1, "a:w:0\nb:c:1\n", {}};
        platform.answerPending();
        QVERIFY(source.guards().when.isEmpty());

        source.refresh();
        platform.answers["bash"] = {0, "a:w:0\nb:c:1\n", {}};
        platform.answerPending();
        QCOMPARE(source.guards().when.value("a", true), false);
        QCOMPARE(source.guards().checked.value("b"), true);
    }

    void aGuardRunForAnOlderMenuIsRunAgain() {
        QTemporaryDir dir;
        MenuSource::Files files{dir.filePath("default.jsonc"), dir.filePath("user.jsonc"), dir.filePath("i18n"), {}};
        Support::write(files.defaults, R"({"a": {"label": "A", "when": "x"}})");
        Support::FakePlatform platform;
        platform.holdRuns = true;
        MenuSource source(files, &platform);
        Support::write(files.defaults, R"({"a": {"label": "A", "when": "x"}, "c": {"label": "C", "when": "w"}})");
        source.reload();
        QCOMPARE(platform.pending.size(), 1);
        platform.answers["bash"] = {0, "a:w:1\nc:w:0\n", {}};
        platform.answerPending();
        // The answer was for the menu before; the new one asked again.
        QCOMPARE(platform.ran.size(), 2);
        QVERIFY(platform.lastRan().arguments.value(1).contains("c:w"));
        QCOMPARE(source.guards().when.value("c", true), false);
    }

    void providersFillTheirMenusWhenAllHaveAnswered() {
        QTemporaryDir dir;
        MenuSource::Files files{dir.filePath("default.jsonc"), dir.filePath("user.jsonc"), dir.filePath("i18n"), {}};
        Support::write(files.defaults, R"({"style": {"label": "Style"}, "style.font": {"label": "Font", "provider": "fonts"},
                                           "power": {"label": "Power", "provider": "power-profiles"},
                                           "apps": {"label": "Apps", "provider": "apps"}})");
        Support::FakePlatform platform;
        platform.respond = [](const Support::FakePlatform::Call &call) -> std::optional<Support::FakePlatform::Answer> {
            const QString script = call.arguments.value(1);
            if (script.contains("omarchy-font-list"))
                return Support::FakePlatform::Answer{0, "Iosevka\tIosevka\tIosevka\n", {}};
            if (script.contains("powerprofilesctl"))
                return Support::FakePlatform::Answer{0, "balanced\tbalanced\tperformance\n", {}};
            return std::nullopt;
        };
        MenuSource source(files, &platform);
        QCOMPARE(source.providerRows().size(), 2);
        QCOMPARE(source.providerRows()["style.font"].value(0).label, QString("Iosevka"));
        QVERIFY(source.providerRows()["style.font"].value(0).isCurrent);
        QVERIFY(!source.providerRows()["power"].value(0).isCurrent);
        QVERIFY(!source.refreshing());
    }
};

QTEST_GUILESS_MAIN(OmarchyMenuTests)
#include "omarchymenu_tests.moc"
