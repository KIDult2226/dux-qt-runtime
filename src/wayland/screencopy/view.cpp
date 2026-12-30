#include "view.hpp"
#include <utility>

#include <qnamespace.h>
#include <qobject.h>
#include <qpointer.h>
#include <qqmlinfo.h>
#include <qquickitem.h>
#include <qquickwindow.h>
#include <qsize.h>
#include <qtmetamacros.h>

#include "../buffer/copyfence.hpp"
#include "../buffer/manager.hpp"
#include "../buffer/qsg.hpp"
#include "manager.hpp"

namespace qs::wayland::screencopy {

ScreencopyView::ScreencopyView(QQuickItem* parent): QQuickItem(parent) {
	this->bImplicitSize.setBinding([this] {
		const auto constraint = this->bConstraintSize.value();
		auto size = this->bSourceSize.value().toSizeF();

		if (constraint.width() != 0 && constraint.height() != 0) {
			size.scale(constraint.width(), constraint.height(), Qt::KeepAspectRatio);
		} else if (constraint.width() != 0) {
			size = QSizeF(constraint.width(), size.height() / constraint.width());
		} else if (constraint.height() != 0) {
			size = QSizeF(size.width() / constraint.height(), constraint.height());
		}

		return size;
	});
}

void ScreencopyView::setCaptureSource(QObject* captureSource) {
	if (captureSource == this->mCaptureSource) return;
	const auto hadContext = this->context != nullptr;
	this->destroyContext(false);

	if (this->mCaptureSource) {
		QObject::disconnect(this->mCaptureSource, nullptr, this, nullptr);
	}

	this->mCaptureSource = captureSource;

	if (captureSource) {
		QObject::connect(
		    captureSource,
		    &QObject::destroyed,
		    this,
		    &ScreencopyView::onCaptureSourceDestroyed
		);

		if (this->completed) this->createContext();
	}

	if (!this->context && hadContext) this->update();
	emit this->captureSourceChanged();
}

void ScreencopyView::onCaptureSourceDestroyed() {
	this->mCaptureSource = nullptr;
	this->destroyContext();
	emit this->captureSourceChanged();
}

void ScreencopyView::onContextStopped() {
	this->destroyContext();
	emit this->stopped();
}

void ScreencopyView::setPaintCursors(bool paintCursors) {
	if (paintCursors == this->mPaintCursors) return;
	this->mPaintCursors = paintCursors;
	if (this->completed && this->context) this->createContext();
	emit this->paintCursorsChanged();
}

void ScreencopyView::setLive(bool live) {
	if (live == this->mLive) return;

	if (live && !this->mLive && this->context) {
		this->context->captureFrame();
	}

	this->mLive = live;
	// Goes back to the full picture.
	if (!live) this->update();
	emit this->liveChanged();
}

void ScreencopyView::createContext() {
	this->destroyContext(false);
	this->context = ScreencopyManager::createContext(this->mCaptureSource, this->mPaintCursors);

	if (!this->context) {
		qmlWarning(this) << "Capture source set to non captureable object.";
		return;
	}

	this->context->setParent(this);

	QObject::connect(
	    this->context,
	    &ScreencopyContext::stopped,
	    this,
	    &ScreencopyView::onContextStopped
	);

	QObject::connect(
	    this->context,
	    &ScreencopyContext::frameCaptured,
	    this,
	    &ScreencopyView::onFrameCaptured
	);

	QObject::connect(
	    this->context,
	    &ScreencopyContext::frontbufferTakenBack,
	    this,
	    &QQuickItem::update
	);

	this->context->captureFrame();
}

void ScreencopyView::destroyContext(bool update) {
	const auto hadContext = this->context != nullptr;
	delete this->context;
	this->context = nullptr;
	this->contextChanged = true;
	this->frameWanted = false;
	this->bHasContent = false;
	this->bSourceSize = QSize();
	if (hadContext && update) this->update();
}

void ScreencopyView::captureFrame() {
	if (this->context) {
		this->frameWanted = true;
		this->context->captureFrame();
	} else qmlWarning(this) << "Cannot capture frame, as no recording context is ready.";
}

void ScreencopyView::onFrameCaptured() {
	this->setFlag(QQuickItem::ItemHasContents);
	this->update();

	this->frameWanted = false;

	// Handlers of the changes below can replace the context.
	const auto context = QPointer(this->context);
	const auto* frontbuffer = context->swapchain().frontbuffer();
	if (!frontbuffer) return;

	auto size = frontbuffer->size();
	if (frontbuffer->transform.flipSize()) size.transpose();

	this->bSourceSize = size;
	if (context && context == this->context) this->bHasContent = true;
}

void ScreencopyView::componentComplete() {
	this->QQuickItem::componentComplete();

	auto* bufManager = buffer::WlBufferManager::instance();
	if (!bufManager->isReady()) {
		QObject::connect(
		    bufManager,
		    &buffer::WlBufferManager::ready,
		    this,
		    &ScreencopyView::onBuffersReady
		);

		bufManager->initWindow(this->window());
	} else {
		this->onBuffersReady();
	}
}

void ScreencopyView::onBuffersReady() {
	this->completed = true;
	if (this->mCaptureSource) this->createContext();
}

QSGNode* ScreencopyView::updatePaintNode(QSGNode* oldNode, UpdatePaintNodeData* /*unused*/) {
	if (!this->context || !this->bHasContent || !this->context->swapchain().frontbuffer()) {
		delete oldNode;
		this->setFlag(QQuickItem::ItemHasContents, false);
		return nullptr;
	}

	// Nodes know their buffers by address, which a new context can use again.
	if (std::exchange(this->contextChanged, false)) {
		delete oldNode;
		oldNode = nullptr;
	}

	auto* node = static_cast<buffer::WlBufferQSGDisplayNode*>(oldNode); // NOLINT

	if (!node) {
		node = new buffer::WlBufferQSGDisplayNode(this->window());
	}

	auto& swapchain = this->context->swapchain();
	node->syncSwapchain(swapchain);
	node->setRect(this->boundingRect());
	node->setFiltering(QSGTexture::Linear); // NOLINT (misc-include-cleaner)

	using LiveSync = buffer::WlBufferQSGDisplayNode::LiveSync;
	const auto sync = node->syncLive(swapchain, this, this->mLive);

	if (sync == LiveSync::Lent) {
		this->context->takeBackFrontbuffer();
	} else if (sync != LiveSync::Kept) {
		// Whatever was copied before no longer is what is displayed.
		QObject::disconnect(this->copyFence);
		swapchain.setReuseFrontbuffer(false);
	}

	if (sync == LiveSync::Copied) {
		// Without a fence there will be a second buffer again.
		this->copyFence = QObject::connect(
		    buffer::CopyFence::ofSync(this->window()),
		    &buffer::CopyFence::passed,
		    this->context,
		    [this](bool ok) {
			    this->context->swapchain().setReuseFrontbuffer(ok);
			    if (this->mLive) this->context->captureFrame();
		    }
		);
	} else if (sync == LiveSync::Shown && (this->mLive || this->frameWanted)) {
		this->context->captureFrame();
	}

	return node;
}

void ScreencopyView::updateImplicitSize() {
	const auto size = this->bImplicitSize.value();
	this->setImplicitSize(size.width(), size.height());
}

} // namespace qs::wayland::screencopy
