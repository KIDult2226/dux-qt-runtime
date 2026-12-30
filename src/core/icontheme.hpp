#pragma once

#include <atomic>
#include <utility>

#include <qcoreevent.h>
#include <qdeadlinetimer.h>
#include <qhash.h>
#include <qlist.h>
#include <qmutex.h>
#include <qobject.h>
#include <qrunnable.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtimer.h>
#include <qtmetamacros.h>
#include <qtypes.h>
#include <qwaitcondition.h>

class IconThemeIndex;

class IconThemeScanner: public QRunnable {
public:
	explicit IconThemeScanner(IconThemeIndex* index, QString theme);

	void run() override;

private:
	IconThemeIndex* index;
	QString theme;
	// Where Qt looks for icons. Read on the main thread.
	QStringList themePaths;
	QStringList loosePaths;
	QString fallbackTheme;
};

// The best file for each icon name of the icon theme, its parents, hicolor and the loose icon
// directories. Scanned on the thread pool, so file() never touches the filesystem.
class IconThemeIndex: public QObject {
	Q_OBJECT;

public:
	// Sets Qt's icon theme as well. An empty name returns to the system theme.
	void setTheme(const QString& theme);

	bool eventFilter(QObject* watched, QEvent* event) override;

	// Indexes the current theme on first use and returns nothing until that scan is done.
	[[nodiscard]] QString file(const QString& icon);
	// Whether Qt has no icon for the name either, so its search can be skipped: without a current
	// icon-theme.cache it tries every folder of the theme. False if the index is not sure, and it
	// never starts the index. Reads the times of some folders, once per pass of the event loop.
	[[nodiscard]] bool rulesOut(const QString& icon);
	// Starts the initial scan. Call on the application thread before fileForImage().
	void ensureStarted();
	// Safe from any thread. Waits until the announced theme has a published scan, then
	// returns the best file for the icon. Used by the icon image provider instead of
	// creating a platform icon engine on its pixmap thread.
	[[nodiscard]] QString fileForImage(const QString& icon);
	[[nodiscard]] qint32 revision() const { return this->mRevision; }
	// Counts the changes of the theme name. Unlike revision() it needs no scan.
	[[nodiscard]] qint32 themeRevision() const { return this->mThemeRevision; }

	static IconThemeIndex* instance();

signals:
	void themeChanged();
	void themeRevisionChanged();
	void revisionChanged();

private slots:
	void onApplicationsChanged();
	void scan();

private:
	// Folders and when they last changed.
	using FolderTimes = QList<std::pair<QString, qint64>>;

	explicit IconThemeIndex();

	void queueFollow();
	void followTheme();
	void announce(const QString& current);
	void index(const QString& theme);
	void onScanCompleted(const QString& theme, QHash<QString, QString> files, FolderTimes folders);
	[[nodiscard]] bool isCurrent();

	QString announcedTheme;
	bool followQueued = false;
	qint32 mThemeRevision = 0;
	QString indexedTheme;
	QHash<QString, QString> files;
	// Folders that change when an icon is installed, also ones that do not exist yet, as they were
	// before the scan. Empty if Qt looks in places the scan does not.
	FolderTimes folders;
	// Qt's fallback theme at the last scan.
	QString fallbackTheme;
	bool checkedCurrent = false;
	// Guards files, announcedTheme and the scan state read by fileForImage().
	mutable QMutex filesMutex;
	QWaitCondition scanDone;
	QString filesTheme;
	bool hasFiles = false;
	qint32 mRevision = 0;
	QTimer rescanTimer;
	// Runs while the last scan found nothing new.
	QDeadlineTimer unchangedUntil;
	bool started = false;
	bool scanInProgress = false;
	bool scanQueued = false;
	// Read by the running scanner. Only one runs at a time.
	std::atomic_bool scanCancelled = false;

	friend class IconThemeScanner;

#ifdef QS_TEST
	friend class TestIconTheme;
#endif
};
