#pragma once

#include <memory>

#include <qobject.h>
#include <qquickwindow.h>
#include <qrect.h>
#include <qsggeometry.h>
#include <qsgmaterial.h>
#include <qsgmaterialshader.h>
#include <qsgnode.h>
#include <qsgrendererinterface.h>
#include <qsgtexture.h>
#include <qsize.h>
#include <qtmetamacros.h>

namespace qs::wayland::buffer {

class LiveNodeSignals: public QObject {
	Q_OBJECT;

signals:
	// Emitted from the render thread, at most once per sync.
	void copyTooSmall();
};

// Interact only from QSG thread.
class LiveMaterial: public QSGMaterial {
public:
	LiveMaterial();

	[[nodiscard]] QSGMaterialType* type() const override;
	[[nodiscard]] QSGMaterialShader*
	createShader(QSGRendererInterface::RenderMode mode) const override;

	// What is drawn, the copy if there is one.
	QSGTexture* texture = nullptr;
	// Invalid without a copy.
	QSize copySize;
	QRectF rect;
	// The largest size in pixels in the last frame that drew this, which transforms and layers
	// can put above the item's size.
	QSizeF drawnSize;
	bool drawnSizeOld = false;
	bool tooSmallSent = false;
	LiveNodeSignals signalling;
};

// Draws a buffer that is captured again and again. A buffer shown at half its size or less is
// drawn from a smaller copy, which leaves the buffer itself free for the next capture. Only for
// OpenGL.
//
// Interact only from QSG thread.
class LiveNode: public QSGGeometryNode {
public:
	explicit LiveNode(QQuickWindow* window);

	// Call first in every sync.
	void setSize(const QRectF& rect, QSize bufferSize);
	[[nodiscard]] bool hasCopy() const { return this->copy != nullptr; }
	// True if there is a copy with enough pixels.
	[[nodiscard]] bool isCopyEnough() const;
	// Takes the buffer's new content. Returns true if it was copied, in which case the buffer can be
	// captured into once the sync's CopyFence passes. Call in a frame, outside of a pass.
	bool update(QSGTexture* buffer);
	[[nodiscard]] const LiveNodeSignals* signalling() const { return &this->material.signalling; }

private:
	bool updateCopy(QSGTexture* buffer);

	QQuickWindow* window;
	QSGGeometry geometry;
	LiveMaterial material;
	QSize bufferSize;
	// The size a copy should have, the buffer's if there should be none.
	QSize size;
	std::unique_ptr<QSGTexture> copy;
	bool copyFailed = false;
};

} // namespace qs::wayland::buffer
