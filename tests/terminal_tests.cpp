#include <QSignalSpy>
#include <QtTest>

#include "terminal.h"

// A script's full output as the view draws it.
class TerminalTests : public QObject {
    Q_OBJECT

    static QString runs(const TerminalModel &model, int line) {
        QStringList out;
        for (const TerminalModel::Run &run : model.lines().value(line))
            out << QStringLiteral("%1%2:%3").arg(run.bold ? "*" : "", run.color, run.text);
        return out.join(" | ");
    }

private slots:
    void coloursAndBoldAreKeptAsRuns() {
        TerminalModel model;
        model.append("plain \x1b[1;32mgreen bold\x1b[0m and \x1b[91mbright red\x1b[39m back\n");
        QCOMPARE(runs(model, 0), QString(":plain  | *2:green bold | : and  | 9:bright red | : back"));
        model.append("\x1b[38;5;196mcube\x1b[38;2;1;2;255mtrue\x1b[m\n");
        QCOMPARE(runs(model, 1), QString("#ff0000:cube | #0102ff:true"));
        // Cursor movement and titles are dropped.
        model.append("\x1b[2K\x1b]0;title\x07" "done\n");
        QCOMPARE(runs(model, 2), QString(":done"));
        QCOMPARE(model.text(), QString("plain green bold and bright red back\ncubetrue\ndone"));
    }

    void piecesMayEndInsideASequenceOrACharacter() {
        TerminalModel model;
        QSignalSpy count(&model, &TerminalModel::countChanged);
        const QByteArray all = "\x1b[33mgelb \xc3\xa4\x1b[0m!\n";
        for (const char c : all)
            model.append(QByteArray(1, c));
        QCOMPARE(runs(model, 0), QString::fromUtf8("3:gelb ä | :!"));
        // The newline at the end opens no empty row; a second one does.
        QCOMPARE(model.rowCount(), 1);
        model.append("\n");
        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.text(), QString::fromUtf8("gelb ä!\n"));
        QVERIFY(count.count() >= 1);
    }

    void aCarriageReturnRewritesItsLine() {
        TerminalModel model;
        model.append("10%\r");
        model.append("50%\r100%\r\n");
        model.append("next\b\b\bw\n");
        QCOMPARE(model.text(), QString("100%\nnw"));
    }

    void tabsGoToTheNextStop() {
        TerminalModel model;
        model.append("a\tb\n12345678\tc\n\x1b[1mbold\x1b[0m\td\n");
        QCOMPARE(model.text(), QString("a       b\n12345678        c\nbold    d"));
    }

    void onlyTheLastLinesAreKept() {
        TerminalModel model;
        QByteArray many;
        for (int i = 0; i < TerminalModel::MaxLines + 5; ++i)
            many += QByteArray::number(i) + '\n';
        model.append(many);
        QCOMPARE(model.rowCount(), TerminalModel::MaxLines);
        QCOMPARE(model.lines().first().first().text, QString("5"));
        model.clear();
        QCOMPARE(model.rowCount(), 0);
        QCOMPARE(model.text(), QString());
    }
};

QTEST_GUILESS_MAIN(TerminalTests)
#include "terminal_tests.moc"
