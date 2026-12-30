#pragma once

#include <atomic>

#include <qset.h>
#include <qstring.h>
#include <qthreadpool.h>
#include <qtmetamacros.h>
#include <qtypes.h>

namespace qs::core {

// Opens files that are about to be read one by one, so a slow disk can work on many of them at
// once. Their content only ends up in the page cache. Does nothing outside of Linux.
class ReadAhead {
public:
	using NameFilter = bool (*)(const QString& name);

	// Only files with names the filter accepts are opened when adding a directory.
	ReadAhead(QString root, NameFilter filter);
	// Drops what was not opened yet. No thread is left afterwards.
	~ReadAhead();
	Q_DISABLE_COPY_MOVE(ReadAhead);

	// Call right before opening a file and right after reading it, from one thread.
	void beforeRead();
	void afterRead();
	// If reading a file made that thread wait, and the root is on a local disk. Cached files
	// normally cause no wait, and are quicker without this.
	[[nodiscard]] bool isUseful() const { return this->useful; }

	void addFile(const QString& path);
	void addDir(const QString& path);

private:
	QString root;
	NameFilter filter;
	qint64 waits = 0;
	bool decided = false;
	bool useful = false;
	QSet<QString> added;
	std::atomic<bool> stopping = false;
	QThreadPool pool;

	void startFile(const QString& path);
	void openDir(const QString& path);
};

} // namespace qs::core
