#include <QAbstractItemModelTester>
#include <QSignalSpy>
#include <QtTest>

#include "config.h"
#include "launcher.h"

namespace {

Row item(const QString &id, const QString &title = {}) {
    Row row;
    row.id = id;
    row.title = title.isEmpty() ? id : title;
    row.type = "application";
    row.action = "open-application";
    return row;
}

QStringList ids(const RowsModel &model) {
    QStringList result;
    for (int i = 0; i < model.rowCount(); ++i)
        result << model.data(model.index(i), RowsModel::IdRole).toString();
    return result;
}

} // namespace

class LauncherTests : public QObject {
    Q_OBJECT

private slots:
    void rowsChangeInPlace() {
        RowsModel model;
        QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::QtTest);
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
        QSignalSpy inserts(&model, &QAbstractItemModel::rowsInserted);
        QSignalSpy removals(&model, &QAbstractItemModel::rowsRemoved);

        model.setRows({Row::section("applications"), item("a"), item("b")});
        QCOMPARE(ids(model), (QStringList{"applications", "a", "b"}));
        QCOMPARE(inserts.size(), 1);

        // Same rows: nothing is said at all.
        model.setRows({Row::section("applications"), item("a"), item("b")});
        QCOMPARE(changes.size(), 0);

        // One row changed and one more: one change, one insertion.
        model.setRows({Row::section("applications"), item("a"), item("c"), item("d")});
        QCOMPARE(changes.size(), 1);
        QCOMPARE(changes.constFirst().at(0).toModelIndex().row(), 2);
        QCOMPARE(inserts.size(), 2);

        model.setRows({Row::section("applications")});
        QCOMPARE(removals.size(), 1);
        QCOMPARE(ids(model), QStringList{"applications"});
        QCOMPARE(resets.size(), 0);
    }

    void sectionsAreTranslatedWhenShown() {
        RowsModel model;
        model.setRows({Row::section("applications"), item("a")});
        QCOMPARE(model.data(model.index(0), RowsModel::KindRole).toString(), QString("section"));
        QCOMPARE(model.data(model.index(0), RowsModel::TitleRole).toString(), QString("Applications"));
        QCOMPARE(model.data(model.index(1), RowsModel::TypeRole).toString(), QString("Application"));
    }

    void theSelectionSkipsSectionsAndStopsAtTheEnds() {
        Launcher launcher;
        launcher.setRows({Row::section("applications"), item("a"), item("b"), Row::section("other"), item("c")});
        QCOMPARE(launcher.selected(), 1);
        launcher.move(-1);
        QCOMPARE(launcher.selected(), 1);
        launcher.move(2);
        QCOMPARE(launcher.selected(), 4);
        launcher.move(5);
        QCOMPARE(launcher.selected(), 4);
        launcher.move(-1);
        QCOMPARE(launcher.selected(), 2);
        // A click on a section header selects nothing new.
        launcher.select(3);
        QCOMPARE(launcher.selected(), 2);
        QCOMPARE(launcher.primaryAction(), QString("Open Application"));

        // New rows keep the selection where the row still is an item.
        launcher.setRows({Row::section("applications"), item("x"), item("y")});
        QCOMPARE(launcher.selected(), 2);
        launcher.setRows({Row::section("applications"), item("x")});
        QCOMPARE(launcher.selected(), 1);
        launcher.setRows({});
        QCOMPARE(launcher.selected(), -1);
        QCOMPARE(launcher.primaryAction(), QString());
        launcher.move(1);
        QCOMPARE(launcher.selected(), -1);
    }

    void aShowStartsOverAndEscapeStepsBack() {
        Launcher launcher;
        launcher.setRows({Row::section("applications"), item("a"), item("b")});
        launcher.show();
        launcher.setQuery("fo");
        launcher.move(1);
        launcher.escape();
        QCOMPARE(launcher.query(), QString());
        QVERIFY(launcher.shown());
        launcher.escape();
        QVERIFY(!launcher.shown());

        // With no pop-to-root timeout a show starts over at once.
        Config config;
        config.popToRootTimeout = 0;
        launcher.setConfig(config, {});
        launcher.setQuery("left over");
        launcher.toggle();
        QVERIFY(launcher.shown());
        QCOMPARE(launcher.query(), QString());
        QCOMPARE(launcher.selected(), 1);
    }

    void theQuerySurvivesAShortHideSelected() {
        Launcher launcher;
        launcher.setRows({Row::section("applications"), item("a"), item("b")});
        launcher.show();
        launcher.setQuery("fo");
        launcher.move(1);
        launcher.hide();
        QSignalSpy selectAll(&launcher, &Launcher::querySelected);
        launcher.show();
        // Within the timeout (90 s by default): where it was, the text
        // selected so typing replaces it.
        QCOMPARE(launcher.query(), QString("fo"));
        QCOMPARE(launcher.selected(), 2);
        QCOMPARE(selectAll.size(), 1);
        // Shift+Esc goes back to the root at once.
        launcher.popToRoot();
        QCOMPARE(launcher.query(), QString());
        QCOMPARE(launcher.selected(), 1);
    }

    void activatingHidesAndSaysWhat() {
        Launcher launcher;
        QSignalSpy activated(&launcher, &Launcher::activated);
        launcher.activate();
        QCOMPARE(activated.size(), 0);
        launcher.setRows({Row::section("applications"), item("app:a"), item("app:b")});
        launcher.show();
        launcher.move(1);
        launcher.activate();
        QVERIFY(!launcher.shown());
        QCOMPARE(activated.size(), 1);
        QCOMPARE(activated.constFirst().at(0).toString(), QString("app:b"));
        QCOMPARE(activated.constFirst().at(1).toString(), QString("open-application"));
    }

    void aClickOutsideHidesUnlessTheConfigKeepsIt() {
        Launcher launcher;
        launcher.show();
        launcher.clickedOutside();
        QVERIFY(!launcher.shown());

        Config config;
        config.keepVisibleOnFocusLoss = true;
        launcher.setConfig(config, {});
        launcher.show();
        launcher.clickedOutside();
        QVERIFY(launcher.shown());
    }
};

QTEST_GUILESS_MAIN(LauncherTests)
#include "launcher_tests.moc"
