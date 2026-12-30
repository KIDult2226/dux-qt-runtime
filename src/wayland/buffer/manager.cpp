
#include "manager.hpp"
#include <cstdint>
#include <utility>

#include <drm_fourcc.h>
#include <qdebug.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qmatrix4x4.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qquickitem.h>
#include <qquickwindow.h>
#include <qsgnode.h>
#include <qsgrendererinterface.h>
#include <qtenvironmentvariables.h>
#include <qtmetamacros.h>
#include <qvectornd.h>

#include "../../core/logcat.hpp"
#include "../../window/proxywindow.hpp"
#include "dmabuf.hpp"
#include "livenode.hpp"
#include "manager_p.hpp"
#include "qsg.hpp"
#include "shm.hpp"

namespace qs::wayland::buffer {

namespace {
QS_LOGGING_CATEGORY(logBuffer, "quickshell.wayland.buffer", QtWarningMsg);
}

void WlBufferRequest::DmaFormat::pushMod(uint64_t mod) {
	if (mod == DRM_FORMAT_MOD_INVALID) {
		this->implicit = true;
	} else {
		this->modifiers.push(mod);
	}
}

bool WlBufferRequest::DmaFormat::modsDefined() const {
	return this->implicit || !this->modifiers.isEmpty();
}

void WlBufferRequest::reset() { *this = WlBufferRequest(); }

WlBuffer* WlBufferSwapchain::createBackbuffer(const WlBufferRequest& request, bool* newBuffer) {
	static const bool noReuse = qEnvironmentVariableIsSet("QS_NO_BUFFER_REUSE");
	auto& buffer = this->presentSecondBuffer ? this->buffer1 : this->buffer2;

	auto* front = this->frontbuffer();
	this->inPlace = this->reuseFrontbuffer && !noReuse && front && front->isCompatible(request);
	if (this->inPlace) {
		this->lent = true;
		buffer.reset();
		return front;
	}

	if (!buffer || !buffer->isCompatible(request) || noReuse) {
		buffer.reset(WlBufferManager::instance()->createBuffer(request));
		if (newBuffer) *newBuffer = true;
	}

	return buffer.get();
}

void WlBufferSwapchain::swapBuffers() {
	this->frame++;
	this->lent = false;
	this->reuseFrontbuffer = false;
	if (!this->inPlace) this->presentSecondBuffer = !this->presentSecondBuffer;
}

void WlBufferSwapchain::takeBackFrontbuffer() {
	// It may have newer content.
	this->frame++;
	this->lent = false;
}

WlBufferManager::WlBufferManager(): p(new WlBufferManagerPrivate(this)) {}

WlBufferManager::~WlBufferManager() { delete this->p; }

WlBufferManager* WlBufferManager::instance() {
	static auto* instance = new WlBufferManager();
	return instance;
}

void WlBufferManager::initWindow(QQuickWindow* window) {
	if (this->p->mRenderFormatsReady) return;
	qCDebug(logBuffer) << "Initializing buffer manager";

	static bool initWaiting = false;
	if (!window || !window->isSceneGraphInitialized()) {
		if (initWaiting) return;
		initWaiting = true;
		qCDebug(logBuffer) << "Waiting for scene graph to come online";
		ProxiedWindow::callOnScenegraphInit([this](QQuickWindow* w) { this->initWindow(w); });
		return;
	}

	qCDebug(logBuffer) << "Initializing render formats";
	this->p->renderFormatsDone(this->p->dmabuf.initRenderFormats(window));
}

bool WlBufferManager::initWithoutWindow() {
	if (this->p->mRenderFormatsReady) return !this->p->mRenderFormatsFailed;
	if (QQuickWindow::graphicsApi() != QSGRendererInterface::OpenGL) return true;

	qCDebug(logBuffer) << "Initializing render formats from the platform display";
	this->p->renderFormatsDone(this->p->dmabuf.initRenderFormatsFromPlatformDisplay());
	return !this->p->mRenderFormatsFailed;
}

bool WlBufferManager::softwareRendering() const { return this->p->dmabuf.softwareRendering(); }

bool WlBufferManager::isReady() const {
	return this->p->mDmabufFormatsReady && this->p->mRenderFormatsReady;
}

[[nodiscard]] WlBuffer* WlBufferManager::createBuffer(const WlBufferRequest& request) {
	static const bool dmabufDisabled = qEnvironmentVariableIsSet("QS_DISABLE_DMABUF");

	qCDebug(logBuffer).nospace() << "Creating buffer from request at " << request.width << 'x'
	                             << request.height;
	qCDebug(logBuffer).nospace() << "  Dmabuf requests on device " << request.dmabuf.device
	                             << " (disabled: " << dmabufDisabled << ')';

	for (const auto& format: request.dmabuf.formats) {
		qCDebug(logBuffer).nospace() << "    Format " << dmabuf::FourCCStr(format.format)
		                             << (format.modifiers.length() == 0 ? " (No modifiers specified)"
		                                                                : "");

		if (format.implicit) {
			qCDebug(logBuffer) << "      Implicit Modifier";
		}

		for (const auto& modifier: format.modifiers) {
			qCDebug(logBuffer) << "      Explicit Modifier" << dmabuf::FourCCModStr(modifier);
		}
	}

	qCDebug(logBuffer).nospace() << "  Shm requests";

	for (const auto& format: request.shm.formats) {
		qCDebug(logBuffer) << "    Format" << format;
	}

	if (request.width == 0 || request.height == 0) {
		qCWarning(logBuffer) << "Cannot create zero-sized buffer.";
		return nullptr;
	}

	if (!dmabufDisabled && !this->p->mRenderFormatsFailed) {
		if (auto* buf = this->p->dmabuf.createDmabuf(request)) return buf;
		qCWarning(logBuffer) << "DMA buffer creation failed, falling back to SHM.";
	}

	return shm::ShmbufManager::createShmbuf(request);
}

WlBufferManagerPrivate::WlBufferManagerPrivate(WlBufferManager* manager)
    : manager(manager)
    , dmabuf(this) {
	// Without feedback no dmabuf formats will ever arrive.
	if (!this->dmabuf.hasFeedback()) this->mDmabufFormatsReady = true;
}

void WlBufferManagerPrivate::renderFormatsDone(bool success) {
	if (!success) {
		qCWarning(
		    logBuffer
		) << "Render format initialization failed. All buffers will fall back to SHM.";
		this->mRenderFormatsFailed = true;
	}

	this->mRenderFormatsReady = true;
	if (this->mDmabufFormatsReady) emit this->manager->ready();
}

void WlBufferManagerPrivate::dmabufReady() {
	this->mDmabufFormatsReady = true;
	if (this->mRenderFormatsReady) emit this->manager->ready();
}

WlBufferQSGDisplayNode::WlBufferQSGDisplayNode(QQuickWindow* window)
    : window(window)
    , imageNode(window->createImageNode()) {
	this->appendChildNode(this->imageNode);
}

WlBufferQSGDisplayNode::~WlBufferQSGDisplayNode() {
	this->show(nullptr);
	delete this->imageNode;
	delete this->liveNode;
}

void WlBufferQSGDisplayNode::show(QSGNode* node) {
	if (this->firstChild() == node) return;
	this->removeAllChildNodes();
	if (node) this->appendChildNode(node);
}

void WlBufferQSGDisplayNode::setRect(const QRectF& rect) {
	const auto* buffer = (this->presentSecondBuffer ? this->buffer2 : this->buffer1).first;
	if (!buffer) return;

	auto matrix = QMatrix4x4();
	auto center = rect.center();
	auto centerX = static_cast<float>(center.x());
	auto centerY = static_cast<float>(center.y());
	matrix.translate(centerX, centerY);
	buffer->transform.apply(matrix);
	matrix.translate(-centerX, -centerY);

	auto viewRect = matrix.mapRect(rect);
	auto bufferSize = buffer->size().toSizeF();

	bufferSize.scale(viewRect.width(), viewRect.height(), Qt::KeepAspectRatio);
	this->imageRect = QRectF(
	    viewRect.x() + viewRect.width() / 2 - bufferSize.width() / 2,
	    viewRect.y() + viewRect.height() / 2 - bufferSize.height() / 2,
	    bufferSize.width(),
	    bufferSize.height()
	);
	this->imageNode->setRect(this->imageRect);

	this->setMatrix(matrix);
}

void WlBufferQSGDisplayNode::setFiltering(QSGTexture::Filtering filtering) {
	this->imageNode->setFiltering(filtering);
}

void WlBufferQSGDisplayNode::syncSwapchain(const WlBufferSwapchain& swapchain) {
	auto* buffer = swapchain.frontbuffer();
	auto& texture = swapchain.presentSecondBuffer ? this->buffer2 : this->buffer1;

	if (swapchain.presentSecondBuffer == this->presentSecondBuffer && texture.first == buffer
	    && swapchain.frame == this->frame)
	{
		return;
	}

	this->presentSecondBuffer = swapchain.presentSecondBuffer;
	this->frame = swapchain.frame;
	this->newContent = true;

	if (texture.first == buffer) {
		texture.second->sync(texture.first, this->window);
	} else {
		texture.first = buffer;
		texture.second.reset(buffer->createQsgTexture(this->window));
	}

	this->imageNode->setTexture(texture.second->texture());
}

WlBufferQSGDisplayNode::LiveSync
WlBufferQSGDisplayNode::syncLive(const WlBufferSwapchain& swapchain, QQuickItem* item, bool live) {
	auto newContent = std::exchange(this->newContent, false);
	auto& [buffer, texture] = this->presentSecondBuffer ? this->buffer2 : this->buffer1;

	live = live && buffer->copyFences();
	if (this->liveNode) this->liveNode->setSize(this->imageRect, buffer->size());

	if (swapchain.isLent()) {
		if (!this->liveNode || !this->liveNode->hasCopy()) this->show(nullptr);
		else if (live && this->liveNode->isCopyEnough()) return LiveSync::Kept;
		return LiveSync::Lent;
	}

	if (!live) {
		this->show(this->imageNode);
		delete std::exchange(this->liveNode, nullptr);
		return LiveSync::Shown;
	}

	if (!this->liveNode) {
		newContent = true;
		this->liveNode = new LiveNode(this->window);
		this->liveNode->setSize(this->imageRect, buffer->size());
		// Without a new capture nothing else asks for the sync that makes a larger copy.
		QObject::connect(
		    this->liveNode->signalling(),
		    &LiveNodeSignals::copyTooSmall,
		    item,
		    &QQuickItem::update,
		    Qt::QueuedConnection
		);
	}

	this->show(this->liveNode);
	if (!newContent && this->liveNode->isCopyEnough()) return LiveSync::Kept;
	if (!this->liveNode->update(texture->texture())) return LiveSync::Shown;

	// The swapchain drops the other buffer with the next capture.
	(this->presentSecondBuffer ? this->buffer1 : this->buffer2) = {};
	return LiveSync::Copied;
}

} // namespace qs::wayland::buffer
