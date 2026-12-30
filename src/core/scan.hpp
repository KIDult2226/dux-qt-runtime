#pragma once

#include <cstddef>

#include <qbytearray.h>
#include <qcontainerfwd.h>
#include <qdir.h>
#include <qhash.h>
#include <qjsengine.h>
#include <qloggingcategory.h>
#include <qset.h>
#include <qvector.h>

#include "logcat.hpp"

QS_DECLARE_LOGGING_CATEGORY(logQmlScanner);

namespace qs::core {
class ReadAhead;
}

// expects canonical paths
class QmlScanner {
public:
	QmlScanner() = default;
	QmlScanner(const QDir& rootPath): rootPath(rootPath) {}

	void scanQmlRoot(const QString& path);

	QVector<QString> scannedFiles;
	QHash<QString, size_t> fileHashes;
	QHash<QString, QString> fileIntercepts;

	struct ScanError {
		QString file;
		QString message;
		int line;
	};

	QVector<ScanError> scanErrors;

	bool readAndHashFile(const QString& path, QByteArray& data);
	[[nodiscard]] bool hasFileContentChanged(const QString& path) const;

private:
	QDir rootPath;
	// QDir::operator== canonicalizes both sides whenever the paths differ, which dominated the scan.
	QSet<QString> visitedDirPaths;
	QSet<QString> scannedDirs;
	QSet<QString> scannedFileSet;
	QSet<QString> followedPaths;
	// Only their hash is needed, which can wait until read-ahead has them all.
	QVector<QString> unreadJsFiles;

	// Only set while scanning.
	qs::core::ReadAhead* readAhead = nullptr;

	bool markFileScanned(const QString& path);

	void scanDir(const QDir& dir);
	bool scanQmlFile(const QString& path, bool& singleton, bool& internal);
	bool scanQmlJson(const QString& path);
	[[nodiscard]] static QPair<QString, QString> jsonToQml(const QJsonValue& value, int indent = 0);

	static QJSEngine* preprocEngine();
};
