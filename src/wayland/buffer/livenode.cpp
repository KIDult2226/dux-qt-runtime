#include "livenode.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>

#include <qmatrix4x4.h>
#include <qopenglcontext.h>
#include <qopenglextrafunctions.h>
#include <qpoint.h>
#include <qquickwindow.h>
#include <qrect.h>
#include <qsggeometry.h>
#include <qsgmaterial.h>
#include <qsgmaterialshader.h>
#include <qsgmaterialtype.h>
#include <qsgnode.h>
#include <qsgrendererinterface.h>
#include <qsgtexture.h>
#include <qsize.h>
#include <qstring.h>
#include <qtmetamacros.h>
#include <rhi/qrhi.h>

namespace qs::wayland::buffer {

namespace {

// Smaller copies would not save anything worth having.
constexpr int MIN_COPY_SIZE = 64;

// Below half a pixel is rounding.
bool hasPixels(QSize copy, QSizeF drawn) {
	return copy.width() + 0.5 > drawn.width() && copy.height() + 0.5 > drawn.height();
}

// The size in pixels at which rect ends up in the render target.
QSizeF drawnSize(const QMatrix4x4& matrix, const QRectF& rect, QSizeF target) {
	const auto pixel = [&](const QPointF& point) {
		const auto clip = matrix.map(point);
		return QPointF(clip.x() * target.width() / 2, clip.y() * target.height() / 2);
	};

	const auto length = [](const QPointF& a, const QPointF& b) {
		return std::hypot(a.x() - b.x(), a.y() - b.y());
	};

	const auto topLeft = pixel(rect.topLeft());
	const auto topRight = pixel(rect.topRight());
	const auto bottomLeft = pixel(rect.bottomLeft());
	const auto bottomRight = pixel(rect.bottomRight());

	return QSizeF(
	    std::max(length(topLeft, topRight), length(bottomLeft, bottomRight)),
	    std::max(length(topLeft, bottomLeft), length(topRight, bottomRight))
	);
}

// QSGTextureMaterial's shader, which Qt does not export.
class LiveShader: public QSGMaterialShader {
public:
	LiveShader() {
		this->setShaderFileName(
		    VertexStage,
		    QStringLiteral(":/qt-project.org/scenegraph/shaders_ng/texture.vert.qsb")
		);
		this->setShaderFileName(
		    FragmentStage,
		    QStringLiteral(":/qt-project.org/scenegraph/shaders_ng/texture.frag.qsb")
		);
	}

	bool updateUniformData(
	    RenderState& state,
	    QSGMaterial* /*newMaterial*/,
	    QSGMaterial* /*oldMaterial*/
	) override {
		auto* data = state.uniformData()->data();

		if (state.isMatrixDirty()) {
			const auto matrix = state.combinedMatrix();
			std::memcpy(data, matrix.constData(), 64);
		}

		if (state.isOpacityDirty()) {
			const auto opacity = state.opacity();
			std::memcpy(data + 64, &opacity, sizeof(opacity)); // NOLINT
		}

		return state.isMatrixDirty() || state.isOpacityDirty();
	}

	void updateSampledImage(
	    RenderState& state,
	    int binding,
	    QSGTexture** texture,
	    QSGMaterial* newMaterial,
	    QSGMaterial* /*oldMaterial*/
	) override {
		if (binding != 1) return;
		auto* material = static_cast<LiveMaterial*>(newMaterial); // NOLINT

		const auto size =
		    drawnSize(state.combinedMatrix(), material->rect, state.viewportRect().size());
		const auto old = std::exchange(material->drawnSizeOld, false);
		material->drawnSize = old ? size : material->drawnSize.expandedTo(size);

		// The buffer has more pixels, but the compositor may be drawing into it.
		if (material->copySize.isValid() && !material->tooSmallSent
		    && !hasPixels(material->copySize, size))
		{
			material->tooSmallSent = true;
			emit material->signalling.copyTooSmall();
		}

		material->texture->setFiltering(QSGTexture::Linear);
		material->texture->commitTextureOperations(state.rhi(), state.resourceUpdateBatch());
		*texture = material->texture;
	}
};

} // namespace

LiveMaterial::LiveMaterial() {
	this->setFlag(Blending);
	// combinedMatrix() is the node's own only outside of merged batches.
	this->setFlag(NoBatching);
}

QSGMaterialType* LiveMaterial::type() const {
	static QSGMaterialType type;
	return &type;
}

QSGMaterialShader* LiveMaterial::createShader(QSGRendererInterface::RenderMode /*mode*/) const {
	return new LiveShader();
}

LiveNode::LiveNode(QQuickWindow* window)
    : window(window)
    , geometry(QSGGeometry::defaultAttributes_TexturedPoint2D(), 4) {
	this->setGeometry(&this->geometry);
	this->setMaterial(&this->material);
}

void LiveNode::setSize(const QRectF& rect, QSize bufferSize) {
	if (rect != this->material.rect) {
		this->material.rect = rect;
		QSGGeometry::updateTexturedRectGeometry(&this->geometry, rect, QRectF(0, 0, 1, 1));
		this->markDirty(DirtyGeometry);
	}

	// Halving keeps the copy above the drawn size, and the same while that is animated.
	const auto needed = (rect.size() * this->window->effectiveDevicePixelRatio())
	                        .expandedTo(this->material.drawnSize);
	this->material.drawnSizeOld = true;
	this->material.tooSmallSent = false;

	this->bufferSize = bufferSize;
	this->size = bufferSize;
	while (std::max(this->size.width(), this->size.height()) > MIN_COPY_SIZE) {
		const auto half = QSize((this->size.width() + 1) / 2, (this->size.height() + 1) / 2);
		if (!hasPixels(half, needed)) break;
		this->size = half;
	}
}

bool LiveNode::isCopyEnough() const {
	return this->copy && this->size.width() <= this->material.copySize.width();
}

bool LiveNode::update(QSGTexture* buffer) {
	this->markDirty(DirtyMaterial);

	if (this->size != this->bufferSize && !this->copyFailed) {
		if (this->updateCopy(buffer)) {
			this->material.texture = this->copy.get();
			return true;
		}

		// It would fail again in every frame.
		this->copyFailed = true;
	}

	this->copy.reset();
	this->material.copySize = QSize();
	this->material.texture = buffer;
	return false;
}

bool LiveNode::updateCopy(QSGTexture* buffer) {
	// OpenGL 2 and ES 2 can't blit.
	auto* context = QOpenGLContext::currentContext();
	if (!context || context->format().majorVersion() < 3) return false;

	const auto create = !this->copy || this->material.copySize != this->size;
	if (create) {
		auto texture = std::unique_ptr<QRhiTexture>(
		    this->window->rhi()
		        ->newTexture(QRhiTexture::RGBA8, this->size, 1, QRhiTexture::RenderTarget)
		);
		if (!texture->create()) return false;

		this->copy.reset(this->window->createTextureFromRhiTexture(
		    texture.release(),
		    QQuickWindow::TextureHasAlphaChannel
		));
		if (!this->copy) return false;
		this->material.copySize = this->size;
	}

	// The names of OpenGL come through Qt, whose build picks its headers.
	// NOLINTBEGIN(misc-include-cleaner)
	const auto id = [](QSGTexture* texture) {
		return static_cast<GLuint>(texture->rhiTexture()->nativeTexture().object);
	};

	// A pass of the frame would only be submitted at its end, and a capture requested that late
	// misses the compositor's next frame.
	this->window->beginExternalCommands();
	auto* gl = context->extraFunctions();
	auto framebuffers = std::array<GLuint, 2>();
	gl->glGenFramebuffers(2, framebuffers.data());

	const auto attach = [&](GLenum target, GLuint framebuffer, GLuint texture) {
		gl->glBindFramebuffer(target, framebuffer);
		gl->glFramebufferTexture2D(target, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
		return gl->glCheckFramebufferStatus(target) == GL_FRAMEBUFFER_COMPLETE;
	};

	auto copied = attach(GL_READ_FRAMEBUFFER, framebuffers[0], id(buffer))
	           && attach(GL_DRAW_FRAMEBUFFER, framebuffers[1], id(this->copy.get()));

	if (copied) {
		if (create) gl->glGetError();
		gl->glDisable(GL_SCISSOR_TEST);
		gl->glBlitFramebuffer(
		    0,
		    0,
		    this->bufferSize.width(),
		    this->bufferSize.height(),
		    0,
		    0,
		    this->size.width(),
		    this->size.height(),
		    GL_COLOR_BUFFER_BIT,
		    GL_LINEAR
		);
		// Not every format can be blitted into every other. Asking each time could stall.
		if (create) copied = gl->glGetError() == GL_NO_ERROR;
	}

	// NOLINTEND(misc-include-cleaner)
	gl->glDeleteFramebuffers(2, framebuffers.data());
	this->window->endExternalCommands();
	return copied;
}

} // namespace qs::wayland::buffer
