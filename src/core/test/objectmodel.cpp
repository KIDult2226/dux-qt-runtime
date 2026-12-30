#include "objectmodel.hpp"

#include <qcontainerfwd.h>
#include <qlist.h>
#include <qobject.h>
#include <qtest.h>
#include <qtestcase.h>
#include <qtypes.h>

#include "../model.hpp"

void TestObjectModel::diffUpdateInsertRemove() {
	QObject a;
	QObject b;
	QObject c;
	QObject d;

	auto model = ObjectModel<QObject>(nullptr);
	model.insertObject(&a);
	model.insertObject(&b);
	model.insertObject(&c);
	QCOMPARE(model.valueList(), (QList<QObject*> {&a, &b, &c}));

	// drop b, append d — relative order of survivors unchanged
	model.diffUpdate({&a, &c, &d});
	QCOMPARE(model.valueList(), (QList<QObject*> {&a, &c, &d}));
}

void TestObjectModel::diffUpdateReorder() {
	QObject a;
	QObject b;
	QObject c;
	QObject d;

	auto model = ObjectModel<QObject>(nullptr);
	model.insertObject(&d);
	model.insertObject(&a);
	model.insertObject(&b);
	model.insertObject(&c);
	QCOMPARE(model.valueList(), (QList<QObject*> {&d, &a, &b, &c}));

	// pure permutation: same elements, different order. Previously turned
	// [d,a,b,c] into [a,b,c,d,a,b,c] because the old row was never removed
	// before inserting at the new index.
	model.diffUpdate({&a, &b, &c, &d});
	QCOMPARE(model.valueList(), (QList<QObject*> {&a, &b, &c, &d}));
}

void TestObjectModel::diffUpdateSignals() {
	QObject a;
	QObject b;
	QObject c;
	QObject d;

	auto model = ObjectModel<QObject>(nullptr);
	model.diffUpdate({&a, &b, &c});

	auto events = QStringList();
	auto context = QObject();
	QObject::connect(&model, &UntypedObjectModel::valuesChanged, &context, [&] {
		events += "values";
		QCOMPARE(model.values(), (QList<QObject*> {&c, &a, &d}));
	});
	QObject::connect(
	    &model,
	    &UntypedObjectModel::objectInsertedPost,
	    &context,
	    [&](QObject* object, qsizetype index) {
		    events += "inserted";
		    QCOMPARE(model.values().value(index), object);
	    }
	);
	QObject::connect(&model, &UntypedObjectModel::objectRemovedPost, &context, [&](QObject* object) {
		events += "removed";
		QVERIFY(!model.values().contains(object));
	});

	model.diffUpdate({&c, &a, &d});
	QCOMPARE(events, (QStringList {"removed", "removed", "inserted", "inserted", "values"}));

	events.clear();
	model.diffUpdate({&c, &a, &d});
	QCOMPARE(events, QStringList());
}

QTEST_MAIN(TestObjectModel);
