#pragma once

#include <cstdint>
#include <memory>

#include <qcontainerfwd.h>
#include <qquickitem.h>
#include <qquickwindow.h>
#include <qsgimagenode.h>
#include <qsgnode.h>
#include <qsgtexture.h>
#include <qvectornd.h>
#include <rhi/qrhi.h>

#include "manager.hpp"

namespace qs::wayland::buffer {

// Interact only from QSG thread.
class WlBufferQSGTexture {
public:
	virtual ~WlBufferQSGTexture() = default;
	Q_DISABLE_COPY_MOVE(WlBufferQSGTexture);

	[[nodiscard]] virtual QSGTexture* texture() const = 0;
	virtual void sync(const WlBuffer* /*buffer*/, QQuickWindow* /*window*/) {}
	// Hands a buffer rendered through target to its readers. Call in a frame, outside of a pass.
	virtual void release(QRhiCommandBuffer* /*commands*/, QRhiTexture* /*target*/) {}

protected:
	WlBufferQSGTexture() = default;
};

class LiveNode;

// Interact only from QSG thread.
class WlBufferQSGDisplayNode: public QSGTransformNode {
public:
	explicit WlBufferQSGDisplayNode(QQuickWindow* window);
	~WlBufferQSGDisplayNode() override;
	Q_DISABLE_COPY_MOVE(WlBufferQSGDisplayNode);

	void syncSwapchain(const WlBufferSwapchain& swapchain);
	void setRect(const QRectF& rect);
	void setFiltering(QSGTexture::Filtering filtering);

	enum class LiveSync : uint8_t {
		// The frontbuffer itself is displayed.
		Shown,
		// A new copy of the frontbuffer is displayed, which is done once the sync's CopyFence passes.
		Copied,
		// The copy made before is still displayed.
		Kept,
		// The frontbuffer is needed, but lent to the compositor. Until it is taken back an old copy is
		// displayed, or nothing.
		Lent,
	};

	// Call after the above, in a frame. item is updated when a copy turns out too small.
	LiveSync syncLive(const WlBufferSwapchain& swapchain, QQuickItem* item, bool live);

private:
	void show(QSGNode* node);

	QQuickWindow* window;
	// One of these at most is a child of this node.
	QSGImageNode* imageNode;
	LiveNode* liveNode = nullptr;
	QRectF imageRect;
	QPair<WlBuffer*, std::unique_ptr<WlBufferQSGTexture>> buffer1;
	QPair<WlBuffer*, std::unique_ptr<WlBufferQSGTexture>> buffer2;
	uint64_t frame = 0;
	bool presentSecondBuffer = false;
	bool newContent = false;
};

} // namespace qs::wayland::buffer
