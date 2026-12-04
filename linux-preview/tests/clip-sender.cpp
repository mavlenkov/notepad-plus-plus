/* Minimal clipboard sender for desktop-seat tests: an independent small
   Qt window that takes clipboard ownership with the exact payload bytes
   read from ./payload and signals ./sender-ready once owned. Runs on the
   platform chosen by its environment (wayland for the Wayland seat test),
   generic platform theme — the payload path never depends on KDE. */
#include <QtWidgets>
#include <cstdio>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QWidget w;
    w.setWindowTitle(QStringLiteral("Clipboard QA sender"));
    w.resize(280, 160);
    w.show();
    w.activateWindow();
    QTimer::singleShot(550, [&] {
        QFile f(QStringLiteral("payload"));
        if (!f.open(QIODevice::ReadOnly))
            qFatal("sender payload");
        QByteArray bytes = f.readAll();
        QClipboard *cb = QApplication::clipboard();
        cb->setText(QString::fromUtf8(bytes), QClipboard::Clipboard);
        if (!cb->ownsClipboard())
            qFatal("independent clipboard sender lacks ownership");
        QFile ready(QStringLiteral("sender-ready"));
        if (!ready.open(QIODevice::WriteOnly))
            qFatal("sender signal");
        ready.write("yes");
    });
    return app.exec();
}
