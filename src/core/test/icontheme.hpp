#pragma once

#include <qobject.h>
#include <qstringlist.h>
#include <qtemporarydir.h>
#include <qtmetamacros.h>

class TestIconTheme: public QObject {
	Q_OBJECT;

private slots:
	void initTestCase();
	void cleanup();
	static void parsesRequests_data(); // NOLINT(readability-identifier-naming)
	static void parsesRequests();
	static void buildsRequests();
	static void keepsEmptyPath();
	static void followsSystemTheme();
	static void followsWindowEvents();
	static void survivesHandlerDeletingWindow();
	void reindexesStartedIndex();
	void keepsStaleScanFromHandlers();
	void replacesScanFinishedBeforeFollow();
	void keepsThemeSetByHandler();
	static void announcesSetOverPendingChange();
	void setsTheme();
	void ranksFiles_data(); // NOLINT(readability-identifier-naming)
	static void ranksFiles();
	void indexesCrossLinkedFolders();
	void dropsCancelledScan();
	void drawsRequestedPixels();
	void drawsDefaultSize();
	static void recolorsText_data(); // NOLINT(readability-identifier-naming)
	void recolorsText();
	void recolorsDefaultSize();
	void recolorsFallback();
	void keepsColorOfFiles();
	void rulesOutMissingIcons_data(); // NOLINT(readability-identifier-naming)
	void rulesOutMissingIcons();
	void noticesInstalledIcon();
	void noticesInstalledApplication();
	void resolvesThemeIconOffMainThread();

private:
	[[nodiscard]] QString folderOf(const QString& theme) const;
	static void rescan();
	void indexLookupTheme() const;
	void useColorTheme() const;

	QTemporaryDir data;
	QStringList themeSearchPaths;
	QStringList looseSearchPaths;
};
