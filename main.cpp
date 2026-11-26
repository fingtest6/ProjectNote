#include "StickyNotesMainWindow.h"
#include "UiFx.h"

#include <QApplication>
#include <QFont>
#include <QIcon>
#include <QLocale>
#include <QPixmapCache>
#include <QTranslator>

int main(int argc, char *argv[])
{
#ifdef Q_OS_WIN
    bool hasPlatformArg = false;
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "-platform") == 0 || qstrncmp(argv[i], "-platform=", 10) == 0) {
            hasPlatformArg = true;
            break;
        }
    }
    if (!hasPlatformArg && qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "windows:fontengine=freetype");
#endif

    QApplication app(argc, argv);
#ifdef Q_OS_ANDROID
    QPixmapCache::setCacheLimit(49152); // 48MB headroom for 3x DPR thumbnails & card layer caches
#else
    QPixmapCache::setCacheLimit(65536); // 64MB cache for thumbnails & card layer caches
#endif
    app.setApplicationName(QStringLiteral("ProjectNote"));
    app.setApplicationDisplayName(QStringLiteral("项目便签"));
    app.setOrganizationName(QStringLiteral("ProjectNote"));
    app.setFont(UiFx::uiFont(9));

    QIcon appIcon;
    appIcon.addFile(QStringLiteral(":/icons/app_icon_32.png"), QSize(32, 32));
    appIcon.addFile(QStringLiteral(":/icons/app_icon_64.png"), QSize(64, 64));
    appIcon.addFile(QStringLiteral(":/icons/app_icon_128.png"), QSize(128, 128));
    appIcon.addFile(QStringLiteral(":/icons/app_icon_256.png"), QSize(256, 256));
    app.setWindowIcon(appIcon);

    QTranslator translator;
    const QStringList uiLanguages = QLocale::system().uiLanguages();
    for (const QString &locale : uiLanguages) {
        const QString baseName = QStringLiteral("ProjectNote_") + QLocale(locale).name();
        if (translator.load(QStringLiteral(":/i18n/") + baseName)) {
            app.installTranslator(&translator);
            break;
        }
    }

    QString overrideDataDir;
    const QStringList args = app.arguments();
    for (int i = 1; i + 1 < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--data-dir")) {
            overrideDataDir = args.at(i + 1);
            break;
        }
    }

    StickyNotesMainWindow win(overrideDataDir);
    win.show();

    return QApplication::exec();
}
