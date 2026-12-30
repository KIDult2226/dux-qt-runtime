#include "scan.hpp"
#include <cmath>
#include <cstddef>
#include <utility>

#include <qbytearrayview.h>
#include <qcontainerfwd.h>
#include <qdir.h>
#include <qfileinfo.h>
#include <qhashfunctions.h>
#include <qjsengine.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qjsonvalue.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qpair.h>
#include <qstring.h>
#include <qtextstream.h>
#include <qtypes.h>

#include "logcat.hpp"
#include "logging.hpp"
#include "readahead.hpp"
#include "scanenv.hpp"

QS_LOGGING_CATEGORY(logQmlScanner, "quickshell.qmlscanner", QtWarningMsg);

namespace {

// Debug lines reach the detailed log even when hidden, which is too slow for one or more per file.
bool logsEachFile() {
	static const auto enabled = [] {
		const auto& category = logQmlScanner();
		const auto name = QLatin1StringView(category.categoryName());
		return category.isDebugEnabled() && qs::log::LogManager::instance()->getFilter(name).debug;
	}();

	return enabled;
}

// Only ever compared with an older hash of the same file, to tell if its content changed.
size_t contentHash(const QByteArray& data) {
	// The global seed can change while running.
	static const size_t seed = QHashSeed::globalSeed();
	return qHashBits(data.constData(), data.size(), seed);
}

// QByteArray::contains steps through every byte. Looking for a rare character of the text first
// skips most of them.
bool containsText(QByteArrayView data, QByteArrayView text, qsizetype rare) {
	for (auto i = data.indexOf(text.at(rare), rare); i != -1; i = data.indexOf(text.at(rare), i + 1))
	{
		if (data.sliced(i - rare).startsWith(text)) return true;
	}

	return false;
}

bool isComponentFile(const QString& name) { return name.at(0).isUpper() && name.endsWith(".qml"); }
bool isJsonFile(const QString& name) { return name.at(0).isUpper() && name.endsWith(".qml.json"); }
bool isScannedName(const QString& name) { return isComponentFile(name) || isJsonFile(name); }

// Loaders and Qt.createComponent name their files in strings, which no import reaches.
void collectSourceFiles(const QString& line, QVector<QString>& sources) {
	for (const auto quote: {u'"', u'\''}) {
		const auto suffix = QString(".qml") + quote;
		for (auto end = line.indexOf(suffix); end != -1; end = line.indexOf(suffix, end + 1)) {
			const auto start = line.lastIndexOf(quote, end);
			if (start == -1) continue;
			sources.push_back(line.sliced(start + 1, end + 3 - start));
		}
	}
}

QString sourceFilePath(const QDir& root, const QDir& current, const QString& source) {
	if (!source.startsWith("root:")) return current.filePath(source);

	auto path = source.sliced(5);
	if (path.startsWith('/')) path = path.sliced(1);
	return root.filePath(path);
}

} // namespace

bool QmlScanner::readAndHashFile(const QString& path, QByteArray& data) {
	auto file = QFile(path);
	if (this->readAhead) this->readAhead->beforeRead();
	if (!file.open(QFile::ReadOnly)) return false;
	data = file.readAll();
	if (this->readAhead) this->readAhead->afterRead();
	this->fileHashes.insert(path, contentHash(data));
	return true;
}

bool QmlScanner::hasFileContentChanged(const QString& path) const {
	auto it = this->fileHashes.constFind(path);
	if (it == this->fileHashes.constEnd()) return true;

	auto file = QFile(path);
	if (!file.open(QFile::ReadOnly)) return true;

	return contentHash(file.readAll()) != it.value();
}

bool QmlScanner::markFileScanned(const QString& path) {
	if (this->scannedFileSet.contains(path)) return false;
	this->scannedFileSet.insert(path);
	this->scannedFiles.push_back(path);
	return true;
}

void QmlScanner::scanDir(const QDir& dir) {
	const auto& path = dir.path();
	if (this->visitedDirPaths.contains(path)) return;
	this->visitedDirPaths.insert(path);

	auto canonical = dir.canonicalPath();
	if (canonical.isEmpty()) canonical = QDir::cleanPath(dir.absolutePath());
	if (this->scannedDirs.contains(canonical)) return;
	this->scannedDirs.insert(canonical);

	qCDebug(logQmlScanner) << "Scanning directory" << path;

	struct Entry {
		QString name;
		bool singleton = false;
		bool internal = false;
	};

	bool seenQmldir = false;
	auto entries = QVector<Entry>();

	for (auto& name: dir.entryList(QDir::Files | QDir::NoDotAndDotDot)) {
		if (this->readAhead && this->readAhead->isUseful()) this->readAhead->addDir(path);

		if (name == "qmldir") {
			qCDebug(
			    logQmlScanner
			) << "Found qmldir file, qmldir synthesization will be disabled for directory"
			  << path;
			seenQmldir = true;
		} else if (isComponentFile(name)) {
			auto& entry = entries.emplaceBack();

			if (this->scanQmlFile(dir.filePath(name), entry.singleton, entry.internal)) {
				entry.name = name;
			} else {
				entries.pop_back();
			}
		} else if (isJsonFile(name)) {
			if (this->scanQmlJson(dir.filePath(name))) {
				entries.push_back({
				    .name = name.first(name.length() - 5),
				    .singleton = true,
				});
			}
		}
	}

	if (!seenQmldir) {
		qCDebug(logQmlScanner) << "Synthesizing qmldir for directory" << path;

		QString qmldir;
		auto stream = QTextStream(&qmldir);

		// can't derive a module name if not in shell path
		if (path.startsWith(this->rootPath.path())) {
			auto end = path.sliced(this->rootPath.path().length());

			// verify we have a valid module name.
			for (auto& c: end) {
				if (c == '/') c = '.';
				else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
				         || c == '_')
				{
				} else {
					qCWarning(logQmlScanner) << "Module path contains invalid characters for a module name: "
					                         << path.sliced(this->rootPath.path().length());
					goto skipadd;
				}
			}

			stream << "module qs" << end << '\n';
		skipadd:;
		} else {
			qCWarning(logQmlScanner) << "Module path" << path << "is outside of the config folder.";
		}

		for (const auto& entry: entries) {
			if (entry.internal) stream << "internal ";
			if (entry.singleton) stream << "singleton ";
			stream << entry.name.sliced(0, entry.name.length() - 4) << " 1.0 " << entry.name << '\n';
		}

		qCDebug(logQmlScanner) << "Synthesized qmldir for" << path << qPrintable("\n" + qmldir);
		this->fileIntercepts.insert(QDir(path).filePath("qmldir"), qmldir);
	}
}

bool QmlScanner::scanQmlFile(const QString& path, bool& singleton, bool& internal) {
	if (!this->markFileScanned(path)) return false;

	if (logsEachFile()) qCDebug(logQmlScanner) << "Scanning qml file" << path;

	QByteArray fileData;
	if (!this->readAndHashFile(path, fileData)) {
		qCWarning(logQmlScanner) << "Failed to open file" << path;
		return false;
	}

	// Past the header only directives and source strings matter; most files have neither.
	const bool hasDirectives = containsText(fileData, "//@ ", 2);
	const bool hasSourceStrings =
	    containsText(fileData, ".qml\"", 1) || containsText(fileData, ".qml'", 1);

	auto stream = QTextStream(&fileData);
	auto imports = QVector<QString>();
	auto sources = QVector<QString>();

	bool inHeader = true;
	auto ifScopes = QVector<bool>();
	bool sourceMasked = false;
	int lineNum = 0;
	QString overrideText;
	bool isOverridden = false;

	auto postError = [&, this](QString error) {
		this->scanErrors.append({.file = path, .message = std::move(error), .line = lineNum});
	};

	while (!stream.atEnd()) {
		if (!inHeader && !hasDirectives && !hasSourceStrings) break;
		++lineNum;
		bool hideMask = false;
		auto rawLine = stream.readLine();
		auto line = rawLine.trimmed();
		if (!sourceMasked && inHeader) {
			if (!singleton && line == "pragma Singleton") {
				singleton = true;
			} else if (line.startsWith("import")) {
				// we don't care about "import qs" as we always load the root folder
				if (auto importCursor = line.indexOf(" qs."); importCursor != -1) {
					importCursor += 4;
					QString path;

					while (importCursor != line.length()) {
						auto c = line.at(importCursor);
						if (c == '.') c = '/';
						else if (c == ' ') break;
						else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
						         || c == '_')
						{
						} else {
							qCWarning(logQmlScanner) << "Import line contains invalid characters: " << line;
							goto next;
						}

						path.append(c);
						importCursor += 1;
					}

					imports.append(this->rootPath.filePath(path));
				} else if (auto startQuot = line.indexOf('"');
				           startQuot != -1 && line.length() >= startQuot + 3)
				{
					auto endQuot = line.indexOf('"', startQuot + 1);
					if (endQuot == -1) continue;

					auto name = line.sliced(startQuot + 1, endQuot - startQuot - 1);
					imports.push_back(name);
				}
			} else if (!internal && line == "//@ pragma Internal") {
				internal = true;
			} else if (line.contains('{')) {
				inHeader = false;
			}
		}

		if (line.startsWith("//@ if ")) {
			auto code = line.sliced(7);
			auto value = QmlScanner::preprocEngine()->evaluate(code, path, 1234);
			bool mask = true;

			if (value.isError()) {
				postError(QString("Evaluating if: %0").arg(value.toString()));
			} else if (!value.isBool()) {
				postError(QString("If expression \"%0\" is not a boolean").arg(value.toString()));
			} else if (value.toBool()) {
				mask = false;
			}
			if (!sourceMasked && mask) hideMask = true;
			mask = sourceMasked || mask; // can't unmask if a nested if passes
			ifScopes.append(mask);
			if (mask) isOverridden = true;
			sourceMasked = mask;
		} else if (line.startsWith("//@ endif")) {
			if (ifScopes.isEmpty()) {
				postError("endif without matching if");
			} else {
				ifScopes.pop_back();

				if (ifScopes.isEmpty()) sourceMasked = false;
				else sourceMasked = ifScopes.last();
			}
		}

		if (!sourceMasked && hasSourceStrings) collectSourceFiles(line, sources);
		if (!hasDirectives) continue;

		if (!hideMask && sourceMasked) overrideText.append("// MASKED: " % rawLine % '\n');
		else overrideText.append(rawLine % '\n');

	next:;
	}

	if (!ifScopes.isEmpty()) {
		postError("unclosed preprocessor if block");
	}

	if (isOverridden) {
		this->fileIntercepts.insert(path, overrideText);
	}

	if (logsEachFile() && !imports.isEmpty()) {
		qCDebug(logQmlScanner) << "Found imports" << imports;
	}

	auto currentdir = QDir(QFileInfo(path).absolutePath());

	if (this->readAhead && this->readAhead->isUseful()) {
		for (const auto& import: imports) {
			const auto file = sourceFilePath(this->rootPath, currentdir, import);
			if (import.endsWith(".js")) this->readAhead->addFile(file);
			else this->readAhead->addDir(file);
		}
	}

	// the root can never be a singleton so it dosent matter if we skip it
	this->scanDir(currentdir);

	for (auto& import: imports) {
		QString ipath;
		if (import.startsWith("root:")) {
			auto path = import.sliced(5);
			if (path.startsWith('/')) path = path.sliced(1);
			ipath = this->rootPath.filePath(path);
		} else {
			ipath = currentdir.filePath(import);
		}

		if (this->followedPaths.contains(ipath)) continue;

		auto pathInfo = QFileInfo(ipath);
		auto cpath = pathInfo.absoluteFilePath();

		if (!pathInfo.exists()) {
			qCWarning(logQmlScanner) << "Ignoring unresolvable import" << ipath << "from" << path;
			continue;
		}

		if (import.endsWith(".js") && pathInfo.isFile()) {
			this->followedPaths.insert(ipath);
			if (this->markFileScanned(cpath)) this->unreadJsFiles.append(cpath);
			continue;
		}

		if (!pathInfo.isDir()) {
			qCDebug(logQmlScanner) << "Ignoring non-directory import" << ipath << "from" << path;
			continue;
		}

		this->followedPaths.insert(ipath);
		this->scanDir(cpath);
	}

	for (const auto& source: sources) {
		if (source.contains("://")) continue;

		const auto info = QFileInfo(sourceFilePath(this->rootPath, currentdir, source));
		const auto dir = QDir::cleanPath(info.absolutePath());
		if (!info.isFile() || !dir.startsWith(this->rootPath.path())) continue;

		this->scanDir(QDir(dir));
	}

	return true;
}

void QmlScanner::scanQmlRoot(const QString& path) {
	bool singleton = false;
	bool internal = false;

	auto readAhead = qs::core::ReadAhead(this->rootPath.path(), isScannedName);
	this->readAhead = &readAhead;
	this->scanQmlFile(path, singleton, internal);
	this->readAhead = nullptr;

	for (const auto& file: std::exchange(this->unreadJsFiles, {})) {
		QByteArray data;
		this->readAndHashFile(file, data);
	}
}

bool QmlScanner::scanQmlJson(const QString& path) {
	qCDebug(logQmlScanner) << "Scanning qml.json file" << path;

	QByteArray data;
	if (!this->readAndHashFile(path, data)) {
		qCWarning(logQmlScanner) << "Failed to open file" << path;
		return false;
	}

	// Importing this makes CI builds fail for some reason.
	QJsonParseError error; // NOLINT (misc-include-cleaner)
	auto json = QJsonDocument::fromJson(data, &error);

	if (error.error != QJsonParseError::NoError) {
		qCCritical(logQmlScanner).nospace()
		    << "Failed to parse qml.json file at " << path << ": " << error.errorString();
		return false;
	}

	const QString body =
	    "pragma Singleton\nimport QtQuick as Q\n\n" % QmlScanner::jsonToQml(json.object()).second;

	qCDebug(logQmlScanner) << "Synthesized qml file for" << path << qPrintable("\n" + body);

	this->fileIntercepts.insert(path.first(path.length() - 5), body);
	this->markFileScanned(path);
	return true;
}

QPair<QString, QString> QmlScanner::jsonToQml(const QJsonValue& value, int indent) {
	if (value.isObject()) {
		const auto& object = value.toObject();

		auto valIter = object.constBegin();

		QString accum = "Q.QtObject {\n";
		for (const auto& key: object.keys()) {
			const auto& val = *valIter++;
			auto [type, repr] = QmlScanner::jsonToQml(val, indent + 2);
			accum += QString(' ').repeated(indent + 2) % "readonly property " % type % ' ' % key % ": "
			       % repr % ";\n";
		}

		accum += QString(' ').repeated(indent) % '}';
		return qMakePair(QStringLiteral("Q.QtObject"), accum);
	} else if (value.isArray()) {
		return qMakePair(
		    QStringLiteral("var"),
		    QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact)
		);
	} else if (value.isString()) {
		const auto& str = value.toString();

		if (str.startsWith('#') && (str.length() == 4 || str.length() == 7 || str.length() == 9)) {
			for (auto c: str.sliced(1)) {
				if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
					goto noncolor;
				}
			}

			return qMakePair(QStringLiteral("Q.color"), '"' % str % '"');
		}

	noncolor:
		return qMakePair(QStringLiteral("string"), '"' % QString(str).replace("\"", "\\\"") % '"');
	} else if (value.isDouble()) {
		auto num = value.toDouble();
		double whole = 0;
		if (std::modf(num, &whole) == 0.0) {
			return qMakePair(QStringLiteral("int"), QString::number(static_cast<int>(whole)));
		} else {
			return qMakePair(QStringLiteral("real"), QString::number(num));
		}
	} else if (value.isBool()) {
		return qMakePair(QStringLiteral("bool"), value.toBool() ? "true" : "false");
	} else {
		return qMakePair(QStringLiteral("var"), "null");
	}
}

QJSEngine* QmlScanner::preprocEngine() {
	static auto* engine = [] {
		auto* engine = new QJSEngine();
		engine->globalObject().setPrototype(engine->newQObject(new qs::scan::env::PreprocEnv()));
		return engine;
	}();

	return engine;
}
