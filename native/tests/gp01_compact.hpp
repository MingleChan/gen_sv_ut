#pragma once
// A separate QApplication is necessary to obtain a real compact logical
// screen. Resizing the sender won't change the recipient's screen geometry.
namespace {
void onScreen(QDialog& dialog, Evidence& evidence, const QString& stage) {
    QTest::qWait(50);
    const auto bounds = dialog.screen()->availableGeometry();
    const auto frame = dialog.frameGeometry();
    auto* close = field<QPushButton>(dialog, "gp01Close");
    ON04_CHECK(close->text()=="关闭");
    const auto point = close->mapToGlobal(close->rect().center());
    evidence.capture(dialog, stage);
    evidence.event("compact-window", {{"stage",stage},{"width",frame.width()},{"height",frame.height()},
                   {"left",frame.left()},{"top",frame.top()},{"screen-width",bounds.width()},
                   {"screen-height",bounds.height()},{"close-x",point.x()},{"close-y",point.y()},
                   {"platform",QGuiApplication::platformName()}});
    ON04_CHECK(bounds.size() == QSize(800,560) && bounds.contains(frame));
    ON04_CHECK(bounds.contains(point) && ux02_routes::hit(close,close->rect().center()));
}

void compactReceiver(const QString& directory, const QString& expected, Evidence& evidence) {
    const auto initial = inventory(directory);
    const auto report = json(read(expected));
    ON04_CHECK(report["integrity"] == "VERIFIED" && directory.size() > 240 && !initial.isEmpty());
    Window receiver;
    receiver.resize(784,510);
    receiver.move(3,3);
    receiver.show();
    ON04_CHECK(QTest::qWaitForWindowExposed(&receiver) && receiver.project().isEmpty());
    auto* dialog = openFromFile(receiver,evidence);
    onScreen(*dialog,evidence,"empty");
    chooseDirectory(*dialog,directory);
    auto* expand = field<QToolButton>(*dialog,"gp01RawToggle");
    ON04_CHECK(QTest::qWaitFor([&]{return expand->isEnabled();},9000));
    ON04_CHECK(visibleLabel(*dialog,"gp01Integrity").contains("VERIFIED"));
    ON04_CHECK(visibleLabel(*dialog,"gp01ReplayQualification").contains("INPUTS_VERIFIED_TOOL_REQUIRED"));
    auto* path = field<QLineEdit>(*dialog,"gp01Directory");
    ON04_CHECK(path->text() == directory && path->isReadOnly() && isExposed(path));
    click(path);
    QApplication::clipboard()->clear();
    QTest::keyClick(path,Qt::Key_A,Qt::ControlModifier);
    ON04_CHECK(path->selectedText()==directory);
    QTest::keyClick(path,Qt::Key_C,Qt::ControlModifier);
    ON04_CHECK(QApplication::clipboard()->text()==directory);
    onScreen(*dialog,evidence,"verified");
    click(expand);
    onScreen(*dialog,evidence,"expanded");
    auto* raw = field<QPlainTextEdit>(*dialog,"gp01OriginalJson");
    ON04_CHECK(isExposed(raw) && raw->isReadOnly());
    click(raw->viewport());
    QApplication::clipboard()->clear();
    QTest::keyClick(raw,Qt::Key_A,Qt::ControlModifier);
    QTest::keyClick(raw,Qt::Key_C,Qt::ControlModifier);
    const auto shown = QApplication::clipboard()->text().toUtf8();
    ON04_CHECK(json(shown) == report);
    write(evidence.path("copied.json"),shown);
    closeVerifier(dialog);
    ON04_CHECK(initial == inventory(directory) && receiver.project().isEmpty());
    evidence.event("compact-receiver", {{"characters",directory.size()},{"closed",true},{"unchanged",true},
                                        {"copied-path",true},{"copied-report",sha(shown)}});
}

void runCompactReceiver(const QString& directory, const QTemporaryDir& temp, Evidence& evidence) {
    QProcess child;
    auto env=QProcessEnvironment::systemEnvironment();
    const auto screen=temp.filePath("compact.json");
    write(screen,R"json({"synchronousWindowSystemEvents":true,"windowFrameMargins":false,"screens":[{"name":"GP01","x":0,"y":0,"width":800,"height":560,"logicalDpi":96,"logicalBaseDpi":96,"dpr":1}]})json");
    env.insert("QT_QPA_PLATFORM","offscreen:configfile="+screen);
    env.insert("SVUT_GP01_EVIDENCE",evidence.path("compact"));
    child.setProcessEnvironment(env);
    child.setProcessChannelMode(QProcess::MergedChannels);
    child.start(QCoreApplication::applicationFilePath(),{"--compact-receiver",directory,evidence.path("full-cli.json")});
    const bool finished = child.waitForFinished(40000);
    const auto output = child.readAll();
    write(evidence.path("compact.log"),output);
    if (!finished || child.exitCode()) qCritical().noquote()<<output.right(1200);
    ON04_CHECK(finished && child.exitStatus()==QProcess::NormalExit && child.exitCode()==0);
}
} // namespace
