#include "scriptmodel.hpp"
#include <algorithm>
#include <cstddef>
#include <utility>

#include <qabstractitemmodel.h>
#include <qcontainerfwd.h>
#include <qdatetime.h>
#include <qhashfunctions.h>
#include <qjsvalue.h>
#include <qjsvalueiterator.h>
#include <qlist.h>
#include <qmetatype.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qstringlist.h>
#include <qtmetamacros.h>
#include <qtversionchecks.h>
#include <qtypes.h>
#include <qurl.h>
#include <qvariant.h>
#include <qvarlengtharray.h>

namespace {
struct RecursionPair {
	const QJSValue* a;
	const QJSValue* b;
	const RecursionPair* previous;
};

bool qjsValueStructuralEq(
    const QJSValue& a,
    const QJSValue& b,
    qsizetype& work,
    const RecursionPair* activePair = nullptr
) {
	++work;
	if (a.strictlyEquals(b)) return true;

	const auto jsValueType = QMetaType::fromType<QJSValue>();
	const auto aIsNative = a.toVariant(QJSValue::RetainJSObjects).metaType() != jsValueType;
	const auto bIsNative = b.toVariant(QJSValue::RetainJSObjects).metaType() != jsValueType;
	if (aIsNative || bIsNative) return false;

	if (!a.isObject() || !b.isObject() || a.isCallable() || b.isCallable()) return false;
	if (a.isArray() != b.isArray()) return false;

	for (const auto* pair = activePair; pair != nullptr; pair = pair->previous) {
		if (a.strictlyEquals(*pair->a) || b.strictlyEquals(*pair->b)) return false;
	}

	const auto nextActivePair = RecursionPair {.a = &a, .b = &b, .previous = activePair};

	auto aIter = QJSValueIterator(a);
	auto bIter = QJSValueIterator(b);

	while (aIter.hasNext()) {
		if (!bIter.hasNext()) return false;

		aIter.next();
		bIter.next();

		const auto aName = aIter.name();
		const auto bName = bIter.name();
		const auto aValue = aIter.value();

		if (aName == bName) {
			const auto bValue = bIter.value();
			if (!qjsValueStructuralEq(aValue, bValue, work, &nextActivePair)) return false;
		} else {
			if (!b.hasOwnProperty(aName)) return false;

			const auto bValue = b.property(aName);
			if (!qjsValueStructuralEq(aValue, bValue, work, &nextActivePair)) return false;
		}
	}

	return !bIter.hasNext();
}

// Records are the values qjsValueStructuralEq looks into.
bool isRecord(const QJSValue& value) {
	return value.isObject() && !value.isCallable()
	    && value.toVariant(QJSValue::RetainJSObjects).metaType() == QMetaType::fromType<QJSValue>();
}

// Picks a few properties of a record that are likely to tell it apart from others like it.
void addTellingProperties(QStringList& names, const QJSValue& record, const QJSValue& other) {
	constexpr auto maxCount = 2;

	if (!isRecord(record)) return;
	const auto otherIsRecord = isRecord(other);

	QStringList same;
	QStringList different;
	auto iter = QJSValueIterator(record);

	while (different.length() != maxCount && iter.hasNext()) {
		iter.next();
		const auto name = iter.name();
		const auto value = iter.value();
		if (!value.isString() && !value.isNumber()) continue;

		if (!otherIsRecord || !value.strictlyEquals(other.property(name))) different.append(name);
		else if (same.length() != maxCount) same.append(name);
	}

	for (const auto& name: different.isEmpty() ? same : different) {
		if (!names.contains(name)) names.append(name);
	}
}

// Values that compare equal always have the same hash. Values without a hash that is cheap and
// sure to agree with the comparison all get the same one, and are left to the comparison.
size_t qjsValueHash(const QJSValue& value, const QStringList& properties) {
	if (value.isString()) return qHash(value.toString());
	if (value.isNumber()) return qHash(value.toNumber());
	if (!value.isObject() || value.isCallable()) return 1;

	const auto variant = value.toVariant(QJSValue::RetainJSObjects);
	const auto type = variant.metaType();
	if (type.flags() & QMetaType::PointerToQObject) return qHash(variant.value<QObject*>());
	if (type == QMetaType::fromType<QUrl>()) return qHash(variant.toUrl());
	if (type == QMetaType::fromType<QDateTime>()) return qHash(variant.toDateTime());
	if (type != QMetaType::fromType<QJSValue>()) return 2;

	size_t hash = 3;

	for (const auto& name: properties) {
		if (!value.hasOwnProperty(name)) continue;
		const auto property = value.property(name);
		if (property.isString()) hash = qHashMulti(hash, name, property.toString());
		else if (property.isNumber()) hash = qHashMulti(hash, name, property.toNumber());
	}

	return hash;
}

// Moves len values forward to index to. Moved blocks are mostly short and the way there long, so
// this shifts what is between in one go, where std::rotate swaps value by value.
// NOLINTBEGIN(cppcoreguidelines-pro-bounds-pointer-arithmetic)
template <typename List>
void moveBlock(List& list, qsizetype from, qsizetype len, qsizetype to) {
	const auto first = list.begin() + from;
	auto block = QVarLengthArray<typename List::value_type, 8>();
	block.reserve(len);

	for (qsizetype i = 0; i != len; ++i) block.append(std::move(first[i]));
	std::move_backward(list.begin() + to, first, first + len);
	std::ranges::move(block, list.begin() + to);
}
// NOLINTEND(cppcoreguidelines-pro-bounds-pointer-arithmetic)

// Finds rows of the old list in the new one and the other way round.
//
// Rows are searched for one by one at first, which is all that small changes need. Once that took
// a few comparisons per row, all rows are numbered with the help of a hash, equal ones with the
// same number, and only the numbers are compared from then on. Numbering is slow if many different
// rows share a hash, so it is given up when it takes half as long as the searches did, and is tried
// again only after much more searching. No update then takes much longer than searching alone.
//
// Getters of the rows and the compared property are expected to return the same value each time.
class RowMatcher {
public:
	explicit RowMatcher(
	    const QList<QJSValue>& oldRows,
	    const QList<QJSValue>& newRows,
	    QString key,
	    ObjectComparison::Enum mode
	)
	    : oldRows(oldRows)
	    , newRows(newRows)
	    , key(std::move(key))
	    , mode(mode) {}

	// Rows before this one are done.
	[[nodiscard]] qsizetype index() const { return this->mIndex; }

	[[nodiscard]] bool equal(qsizetype oldIndex, qsizetype newIndex) {
		if (this->numbered) return this->oldId(oldIndex) == this->newId(newIndex);

		const auto& a = this->oldRows.at(oldIndex);
		const auto& b = this->newRows.at(newIndex);
		return a.strictlyEquals(b) || this->comparedEqual(this->compared(a), this->compared(b));
	}

	// The first row of the old list that equals a row of the new one, or -1. The rows at index
	// must be known to differ.
	[[nodiscard]] qsizetype findOld(qsizetype newIndex) {
		const auto start = newIndex == this->mIndex ? this->mIndex + 1 : this->mIndex;
		if (!this->tryNumber()) return this->find(this->oldRows, start, this->newRows.at(newIndex));

		const auto id = this->newId(newIndex);
		if (this->oldLeft.at(id) == 0) return -1;
		const auto found = this->oldIds.indexOf(id, start - this->firstNumbered);
		return found == -1 ? -1 : found + this->firstNumbered;
	}

	[[nodiscard]] bool newHas(qsizetype oldIndex) {
		const auto start = oldIndex == this->mIndex ? this->mIndex + 1 : this->mIndex;
		if (this->tryNumber()) return this->newLeft.at(this->oldId(oldIndex)) != 0;
		return this->find(this->newRows, start, this->oldRows.at(oldIndex)) != -1;
	}

	// These follow what happens to the old list.

	void kept() {
		if (this->numbered) {
			--this->oldLeft[this->oldId(this->mIndex)];
			--this->newLeft[this->newId(this->mIndex)];
		}

		++this->mIndex;
	}

	void removed(qsizetype count) {
		if (!this->numbered) return;
		for (qsizetype i = 0; i != count; ++i) --this->oldLeft[this->oldId(this->mIndex + i)];
		this->oldIds.remove(this->mIndex - this->firstNumbered, count);
	}

	void inserted(qsizetype count) {
		if (this->numbered) {
			for (qsizetype i = 0; i != count; ++i) --this->newLeft[this->newId(this->mIndex + i)];
			this->oldIds.insert(this->mIndex - this->firstNumbered, count, -1);
		}

		this->mIndex += count;
	}

	void moved(qsizetype from, qsizetype count) {
		if (this->numbered) {
			moveBlock(
			    this->oldIds,
			    from - this->firstNumbered,
			    count,
			    this->mIndex - this->firstNumbered
			);
		}

		for (qsizetype i = 0; i != count; ++i) this->kept();
	}

private:
	struct Known {
		const QJSValue* value;
		QJSValue compared;
		size_t hash;
		qint32 next; // id of another value in the same bucket, or -1
	};

	[[nodiscard]] qint32 oldId(qsizetype i) const { return this->oldIds.at(i - this->firstNumbered); }
	[[nodiscard]] qint32 newId(qsizetype i) const { return this->newIds.at(i - this->firstNumbered); }

	[[nodiscard]] QJSValue compared(const QJSValue& value) const {
		if (!this->key.isEmpty() && value.hasProperty(this->key)) return value.property(this->key);
		return value;
	}

	[[nodiscard]] bool comparedEqual(const QJSValue& a, const QJSValue& b) {
		if (this->mode == ObjectComparison::Structure) return qjsValueStructuralEq(a, b, this->work);
		++this->work;
		return a.strictlyEquals(b);
	}

	[[nodiscard]] qsizetype
	find(const QList<QJSValue>& rows, qsizetype start, const QJSValue& value) {
		const auto comparedValue = this->compared(value);

		for (auto i = start; i != rows.length(); ++i) {
			const auto& row = rows.at(i);
			if (row.strictlyEquals(value) || this->comparedEqual(this->compared(row), comparedValue)) {
				return i;
			}
		}

		return -1;
	}

	bool tryNumber() {
		if (this->numbered || this->work < this->numberAt) return this->numbered;

		const auto searched = this->work;
		this->numbered = this->number(searched + searched / 2);
		this->work = searched;
		this->numberAt = searched * 4;
		return this->numbered;
	}

	// Numbers the rows from index on, unless that takes more work than allowed.
	bool number(qsizetype maxWork) {
		const auto oldCount = this->oldRows.length() - this->mIndex;
		const auto newCount = this->newRows.length() - this->mIndex;

		QStringList properties;
		const auto a = this->compared(this->oldRows.at(this->mIndex));
		const auto b = this->compared(this->newRows.at(this->mIndex));
		addTellingProperties(properties, a, b);
		addTellingProperties(properties, b, a);

		QVarLengthArray<Known, 8> known;
		QVarLengthArray<qint32, 64> buckets; // id of the last value in each bucket, or -1
		known.reserve(oldCount + newCount);
		buckets.resize(oldCount + newCount, -1);

		// Rows that stayed mostly follow each other as before.
		qint32 likely = 0;

		auto idOf = [&, this](const QJSValue& value) -> qint32 {
			if (likely < known.length() && known.at(likely).value->strictlyEquals(value)) return likely;

			auto compared = this->compared(value);
			const auto hash = qjsValueHash(compared, properties);
			auto& first = buckets[static_cast<qsizetype>(hash % buckets.length())];

			for (auto id = first; id != -1; id = known.at(id).next) {
				const auto& other = known.at(id);
				if (other.hash != hash) continue;
				if (other.value->strictlyEquals(value)) return id;
				if (this->comparedEqual(other.compared, compared)) return id;
				if (this->work > maxWork) return -1;
			}

			known.append({.value = &value, .compared = std::move(compared), .hash = hash, .next = first});
			first = static_cast<qint32>(known.length() - 1);
			return first;
		};

		auto numberRows = [&, this](const QList<QJSValue>& rows, QVarLengthArray<qint32, 64>& ids) {
			likely = 0;
			ids.clear();
			ids.reserve(rows.length() - this->mIndex);

			for (auto i = this->mIndex; i != rows.length(); ++i) {
				const auto id = idOf(rows.at(i));
				if (id == -1) return false;
				ids.append(id);
				likely = id + 1;
			}

			return true;
		};

		if (!numberRows(this->oldRows, this->oldIds) || !numberRows(this->newRows, this->newIds)) {
			return false;
		}

		this->firstNumbered = this->mIndex;
		this->oldLeft.resize(known.length(), 0);
		this->newLeft.resize(known.length(), 0);
		for (auto id: this->oldIds) ++this->oldLeft[id];
		for (auto id: this->newIds) ++this->newLeft[id];
		return true;
	}

	const QList<QJSValue>& oldRows;
	const QList<QJSValue>& newRows;
	QString key;
	ObjectComparison::Enum mode;
	qsizetype mIndex = 0;
	qsizetype work = 0; // values compared while searching
	// the work after which rows are numbered
	qsizetype numberAt = (this->oldRows.length() + this->newRows.length()) * 2 + 16;
	bool numbered = false;
	qsizetype firstNumbered = 0;
	QVarLengthArray<qint32, 64> oldIds;
	QVarLengthArray<qint32, 64> newIds;
	// How many rows with each id are not done yet.
	QVarLengthArray<qint32, 64> oldLeft;
	QVarLengthArray<qint32, 64> newLeft;
};
} // namespace

bool ScriptModel::updateValuesUnique(const QList<QJSValue>& newValues) {
	auto anyChanges = false;

	this->isModifying = true;
	this->mValues.reserve(newValues.size());

	auto rows = RowMatcher(this->mValues, newValues, this->cmpKey, this->mComparisonMode);
	const auto newLength = static_cast<qint32>(newValues.length());

	while (true) {
		const auto oldLength = static_cast<qint32>(this->mValues.length());
		const auto index = static_cast<qint32>(rows.index());

		if (index == newLength) {
			if (index == oldLength) break;

			this->beginRemoveRows(QModelIndex(), index, oldLength - 1);
			this->mValues.remove(index, oldLength - index);
			this->endRemoveRows();
			anyChanges = true;

			break;
		} else if (index == oldLength) {
			// Prior branch ensures length is at least 1.
			this->beginInsertRows(QModelIndex(), index, newLength - 1);
			this->mValues.append(newValues.sliced(index));
			this->endInsertRows();
			anyChanges = true;

			break;
		} else if (rows.equal(index, index)) {
			rows.kept();
			continue;
		}

		const auto from = static_cast<qint32>(rows.findOld(index));

		if (from == -1) {
			auto end = index + 1;
			while (end != newLength && rows.findOld(end) == -1) ++end;
			const auto len = end - index;

			this->beginInsertRows(QModelIndex(), index, end - 1);
#if QT_VERSION <= QT_VERSION_CHECK(6, 8, 0)
			this->mValues.resize(this->mValues.length() + len);
#else
			this->mValues.resizeForOverwrite(this->mValues.length() + len);
#endif
			auto iter = this->mValues.begin() + index;
			std::move_backward(iter, this->mValues.end() - len, this->mValues.end());
			std::copy_n(newValues.begin() + index, len, iter);
			rows.inserted(len);
			this->endInsertRows();
			anyChanges = true;
		} else if (!rows.newHas(index)) {
			// Remove any entries we would otherwise move around that aren't in the new list.
			auto end = index + 1;
			while (end != oldLength && !rows.newHas(end)) ++end;

			this->beginRemoveRows(QModelIndex(), index, end - 1);
			rows.removed(end - index);
			this->mValues.remove(index, end - index);
			this->endRemoveRows();
			anyChanges = true;
		} else {
			// Capture a whole move sequence as a single operation if possible.
			auto len = 1;
			while (from + len != oldLength && index + len != newLength
			       && rows.equal(from + len, index + len))
			{
				++len;
			}

			this->beginMoveRows(QModelIndex(), from, from + len - 1, QModelIndex(), index);
			moveBlock(this->mValues, from, len, index);
			rows.moved(from, len);
			this->endMoveRows();
			anyChanges = true;
		}
	}

	for (auto i = 0; i != this->mValues.length();) {
		if (this->mValues.at(i).strictlyEquals(newValues.at(i))) {
			++i;
			continue;
		}

		auto first = i;

		do {
			this->mValues.replace(i, newValues.at(i));
			++i;
		} while (i != this->mValues.length() && !this->mValues.at(i).strictlyEquals(newValues.at(i)));

		this->dataChanged(
		    this->index(first, 0, QModelIndex()),
		    this->index(i - 1, 0, QModelIndex()),
		    {Qt::UserRole}
		);

		anyChanges = true;
	}

	this->isModifying = false;

	if (this->stagedValues.has_value()) {
		auto values = *this->stagedValues;
		this->stagedValues.reset();
		anyChanges |= this->updateValuesUnique(values);
	}

	return anyChanges;
}

void ScriptModel::setValues(const QList<QJSValue>& newValues) {
	// Re-entrant modification waits for the original modification to complete to avoid mishandled duplicates.
	if (this->isModifying) {
		this->stagedValues = newValues;
		return;
	}

	auto changed = this->updateValuesUnique(newValues);
	if (changed) emit this->valuesChanged();
}

void ScriptModel::setObjectProp(const QString& objectProp) {
	if (objectProp == this->cmpKey) return;
	this->cmpKey = objectProp;
	emit this->objectPropChanged();
}

void ScriptModel::setComparisonMode(ObjectComparison::Enum comparisonMode) {
	if (comparisonMode == this->mComparisonMode) return;
	this->mComparisonMode = comparisonMode;
	emit this->comparisonModeChanged();
}

qint32 ScriptModel::rowCount(const QModelIndex& parent) const {
	if (parent != QModelIndex()) return 0;
	return static_cast<qint32>(this->mValues.length());
}

QVariant ScriptModel::data(const QModelIndex& index, qint32 role) const {
	if (role != Qt::UserRole) return QVariant();
	return this->mValues.at(index.row()).toVariant(QJSValue::RetainJSObjects);
}

QHash<int, QByteArray> ScriptModel::roleNames() const { return {{Qt::UserRole, "modelData"}}; }
