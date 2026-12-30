#include "readahead.hpp"
#include <utility>

#include <qstring.h>
#include <qsystemdetection.h>

#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <linux/magic.h>
#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qtypes.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <unistd.h>
#endif

namespace qs::core {

#ifdef Q_OS_LINUX
namespace {

// Each has one file open at a time. They wait for the disk, so the number of cores is no limit.
constexpr auto MAX_THREADS = 4;

// The kernel reads ahead by itself while a larger file is read.
constexpr auto MAX_LENGTH = 512 * 1024;

qint64 threadWaits() {
	struct rusage usage = {}; // NOLINT(misc-include-cleaner)
	getrusage(RUSAGE_THREAD, &usage);
	return usage.ru_nvcsw;
}

// Not in the kernel headers, or only in newer ones.
constexpr quint32 ZFS_ID = 0x2fc12fc1;
constexpr quint32 BCACHEFS_ID = 0xca451a4e;

// Only file systems known to be fine with it. On NFS 4 a thread that opens a file while another one
// opens or closes it can be left waiting for 5 seconds, and the scan opens these files too.
// overlayfs is not listed, as it doesn't tell what is below it.
bool isLocal(const QString& path) {
	struct statfs info = {};
	if (statfs(QFile::encodeName(path).constData(), &info) != 0) return false;

	switch (static_cast<quint32>(info.f_type)) {
	case EXT4_SUPER_MAGIC: // ext2 and ext3 too
	case XFS_SUPER_MAGIC:
	case BTRFS_SUPER_MAGIC:
	case F2FS_SUPER_MAGIC:
	case ZFS_ID:
	case BCACHEFS_ID:
	case TMPFS_MAGIC:
	case SQUASHFS_MAGIC:
	case EROFS_SUPER_MAGIC_V1: return true;
	default: return false;
	}
}

void openFile(const QString& path) {
	if (!isLocal(path)) return;

	// Opening a FIFO or a device could block or have side effects.
	const auto name = QFile::encodeName(path);
	struct stat info = {};
	if (stat(name.constData(), &info) != 0 || !S_ISREG(info.st_mode)) return;

	const auto fd = open(name.constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_NOCTTY);
	if (fd == -1) return;

	posix_fadvise(fd, 0, MAX_LENGTH, POSIX_FADV_WILLNEED);
	close(fd);
}

} // namespace

ReadAhead::ReadAhead(QString root, NameFilter filter): root(std::move(root)), filter(filter) {
	this->pool.setMaxThreadCount(MAX_THREADS);
}

ReadAhead::~ReadAhead() {
	this->stopping = true;
	this->pool.clear();
	this->pool.waitForDone();
}

void ReadAhead::beforeRead() {
	if (!this->decided) this->waits = threadWaits();
}

void ReadAhead::afterRead() {
	if (this->decided || threadWaits() == this->waits) return;
	this->decided = true;
	this->useful = isLocal(this->root);
}

void ReadAhead::addFile(const QString& path) {
	const auto file = QFileInfo(path).absoluteFilePath();
	if (this->added.contains(file)) return;
	this->added.insert(file);
	this->startFile(file);
}

void ReadAhead::addDir(const QString& path) {
	const auto dir = QFileInfo(path).absoluteFilePath();
	if (this->added.contains(dir)) return;
	this->added.insert(dir);
	this->pool.start([this, dir] { this->openDir(dir); }, 1);
}

void ReadAhead::startFile(const QString& path) {
	this->pool.start([this, path] {
		if (!this->stopping) openFile(path);
	});
}

void ReadAhead::openDir(const QString& path) {
	if (this->stopping || !isLocal(path)) return;
	const auto dir = QDir(path);

	for (const auto& name: dir.entryList(QDir::Files | QDir::NoDotAndDotDot)) {
		if (this->stopping) return;
		if (this->filter(name)) this->startFile(dir.filePath(name));
	}
}
#else
ReadAhead::ReadAhead(QString root, NameFilter filter): root(std::move(root)), filter(filter) {}
ReadAhead::~ReadAhead() = default;
void ReadAhead::beforeRead() {}
void ReadAhead::afterRead() {}
void ReadAhead::addFile(const QString& /*path*/) {}
void ReadAhead::addDir(const QString& /*path*/) {}
#endif

} // namespace qs::core
