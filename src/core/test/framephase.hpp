#pragma once

#include <qobject.h>
#include <qtmetamacros.h>

class TestFramePhase: public QObject {
	Q_OBJECT;

private slots:
	static void callbackCadence();
	static void presentedRefresh120Hz();
	static void presentedMeasuredPeriod();
	static void discardedFallsBack();
};
