#include "shm.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <utility>

#include <private/qwaylanddisplay_p.h>
#include <private/qwaylandintegration_p.h>
#include <private/qwaylandshm_p.h>
#include <private/qwaylandshmbackingstore_p.h>
#include <qdebug.h>
#include <qimage.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qopenglcontext.h>
#include <qopenglfunctions.h>
#include <qquickwindow.h>
#include <qrect.h>
#include <qscopeguard.h>
#include <qsize.h>
#include <qsysinfo.h>
#include <qtypes.h>
#include <rhi/qrhi.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <unistd.h>
#include <wayland-client-protocol.h>

#include "../../core/logcat.hpp"
#include "manager.hpp"

namespace qs::wayland::buffer::shm {

namespace {
QS_LOGGING_CATEGORY(logShm, "quickshell.wayland.buffer.shm", QtWarningMsg);
}

bool WlShmBuffer::isCompatible(const WlBufferRequest& request) const {
	if (QSize(static_cast<int>(request.width), static_cast<int>(request.height)) != this->size()) {
		return false;
	}

	auto matchingFormat = std::ranges::find(request.shm.formats, this->format);
	return matchingFormat != request.shm.formats.end();
}

QDebug& operator<<(QDebug& debug, const WlShmBuffer* buffer) {
	auto saver = QDebugStateSaver(debug);
	debug.nospace();

	if (buffer) {
		auto fmt = QtWaylandClient::QWaylandShm::formatFrom(
		    static_cast<::wl_shm_format>(buffer->format) // NOLINT
		);

		debug << "WlShmBuffer(" << static_cast<const void*>(buffer) << ", size=" << buffer->size()
		      << ", format=" << fmt << ')';
	} else {
		debug << "WlShmBuffer(0x0)";
	}

	return debug;
}

WlShmBuffer::~WlShmBuffer() { qCDebug(logShm) << "Destroyed" << this; }

WlBufferQSGTexture* WlShmBuffer::createQsgTexture(QQuickWindow* window) const {
	auto* texture = new WlShmBufferQSGTexture();

	// If the QWaylandShmBuffer is destroyed before the QSGTexture, we'll hit a UAF
	// in the render thread.
	texture->shmBuffer = this->shmBuffer;

	texture->qsgTexture.reset(window->createTextureFromImage(*this->shmBuffer->image()));
	texture->sync(this, window);
	return texture;
}

void WlShmBufferQSGTexture::sync(const WlBuffer* /*unused*/, QQuickWindow* window) {
	// This is both dumb and expensive. We should use an RHI texture and render images into
	// it more intelligently, but shm buffers are already a horribly slow fallback path,
	// to the point where it barely matters.
	this->qsgTexture.reset(window->createTextureFromImage(*this->shmBuffer->image()));
}

WlBuffer* ShmbufManager::createShmbuf(const WlBufferRequest& request) {
	if (request.shm.formats.isEmpty()) return nullptr;

	static const auto* waylandIntegration = QtWaylandClient::QWaylandIntegration::instance();
	auto* display = waylandIntegration->display();

	// Its probably fine...
	auto format = request.shm.formats[0];

	auto* buffer = new WlShmBuffer(
	    new QtWaylandClient::QWaylandShmBuffer(
	        display,
	        QSize(static_cast<int>(request.width), static_cast<int>(request.height)),
	        QtWaylandClient::QWaylandShm::formatFrom(static_cast<::wl_shm_format>(format)) // NOLINT
	    ),
	    format
	);

	qCDebug(logShm) << "Created shmbuf" << buffer;
	return buffer;
}

WlShmTarget::~WlShmTarget() {
	if (this->mBuffer) wl_buffer_destroy(this->mBuffer); // NOLINT(misc-include-cleaner)
	// Drop the image before the memory it wraps.
	this->mImage = QImage();
	if (this->memory) munmap(this->memory, this->length);
}

WlShmTarget* WlShmTarget::create(QSize size, uint32_t format) {
	static const auto* waylandIntegration = QtWaylandClient::QWaylandIntegration::instance();
	auto* shm = waylandIntegration->display()->shm();
	if (!shm || size.isEmpty()) return nullptr;

	const auto stride = static_cast<qsizetype>(size.width()) * 4;
	const auto length = static_cast<size_t>(stride) * static_cast<size_t>(size.height());
	if (length > static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
		qCWarning(logShm) << "Shm buffer of size" << size << "is too large.";
		return nullptr;
	}

	auto fd = memfd_create("quickshell:shm", MFD_CLOEXEC);
	if (fd == -1) {
		qCWarning(logShm) << "Failed to create shm memory:" << qt_error_string(-1);
		return nullptr;
	}

	auto closeFd = qScopeGuard([&] { close(fd); });
	if (ftruncate(fd, static_cast<off_t>(length)) == -1) {
		qCWarning(logShm) << "Failed to size shm memory:" << qt_error_string(-1);
		return nullptr;
	}

	auto* memory = mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (memory == MAP_FAILED) { // NOLINT
		qCWarning(logShm) << "Failed to map shm memory:" << qt_error_string(-1);
		return nullptr;
	}

	// Unmaps memory on failure.
	auto buffer = std::unique_ptr<WlShmTarget>(new WlShmTarget());
	buffer->memory = memory;
	buffer->length = length;
	buffer->format = format;
	buffer->mImage = QImage(
	    static_cast<uchar*>(memory),
	    size.width(),
	    size.height(),
	    stride,
	    QtWaylandClient::QWaylandShm::formatFrom(static_cast<::wl_shm_format>(format)) // NOLINT
	);

	// NOLINTNEXTLINE(misc-include-cleaner)
	auto* pool = wl_shm_create_pool(shm->object(), fd, static_cast<int32_t>(length));
	if (pool) {
		buffer->mBuffer = wl_shm_pool_create_buffer( // NOLINT(misc-include-cleaner)
		    pool,
		    0,
		    size.width(),
		    size.height(),
		    static_cast<int32_t>(stride),
		    format
		);
		wl_shm_pool_destroy(pool); // NOLINT(misc-include-cleaner)
	}

	if (!buffer->mBuffer) {
		qCWarning(logShm) << "Failed to create shm buffer of size" << size;
		return nullptr;
	}

	qCDebug(logShm) << "Created shm target of size" << size;
	return buffer.release();
}

namespace {

// The names of OpenGL come through Qt, whose build picks its headers.
// NOLINTBEGIN(misc-include-cleaner)

// OpenGL ES headers name these differently or not at all.
constexpr GLenum BGRA = 0x80E1;
constexpr GLenum PACK_ROW_LENGTH = 0x0D02;
constexpr GLenum PACK_SKIP_ROWS = 0x0D03;
constexpr GLenum PACK_SKIP_PIXELS = 0x0D04;
constexpr GLenum PIXEL_PACK_BUFFER = 0x88EB;
constexpr GLenum PIXEL_PACK_BUFFER_BINDING = 0x88ED;
constexpr GLenum COLOR_READ_TYPE = 0x8B9A;
constexpr GLenum COLOR_READ_FORMAT = 0x8B9B;

// Calls back with the texture in the bound framebuffer.
template <typename F>
void withFramebuffer(QRhiCommandBuffer* commands, QRhiTexture* texture, const F& callback) {
	commands->beginExternal();
	auto* context = QOpenGLContext::currentContext();
	auto* gl = context->functions();
	const auto name = static_cast<GLuint>(texture->nativeTexture().object);
	GLuint framebuffer = 0;
	gl->glGenFramebuffers(1, &framebuffer);
	gl->glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
	gl->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, name, 0);
	callback(gl);
	gl->glBindFramebuffer(GL_FRAMEBUFFER, context->defaultFramebufferObject());
	gl->glDeleteFramebuffers(1, &framebuffer);
	commands->endExternal();
}

} // namespace

std::unique_ptr<QRhiTexture>
WlShmTarget::createReadable(QRhi* rhi, QRhiCommandBuffer* commands, QSize size) {
	// The formats of wl_shm are little endian.
	if (QSysInfo::ByteOrder != QSysInfo::LittleEndian) return nullptr;
	if (rhi->backend() != QRhi::OpenGLES2) return nullptr;
	auto* context = QOpenGLContext::currentContext();
	if (!context) return nullptr;
	// PACK_ROW_LENGTH came with OpenGL ES 3.
	const auto es = context->isOpenGLES();
	if (es && context->format().majorVersion() < 3) return nullptr;

	const auto flags = QRhiTexture::RenderTarget | QRhiTexture::UsedAsTransferSource;
	if (!rhi->isTextureFormatSupported(QRhiTexture::BGRA8, flags)) return nullptr;
	auto texture = std::unique_ptr<QRhiTexture>(rhi->newTexture(QRhiTexture::BGRA8, size, 1, flags));
	if (!texture->create()) return nullptr;

	auto usable = false;
	withFramebuffer(commands, texture.get(), [&](QOpenGLFunctions* gl) {
		usable = gl->glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
		if (!usable || !es) return;
		// OpenGL ES reads RGBA and one more format, which the driver picks for each framebuffer.
		GLint format = 0;
		GLint type = 0;
		gl->glGetIntegerv(COLOR_READ_FORMAT, &format);
		gl->glGetIntegerv(COLOR_READ_TYPE, &type);
		usable = std::cmp_equal(format, BGRA) && type == GL_UNSIGNED_BYTE;
	});
	return usable ? std::move(texture) : nullptr;
}

// Others are RGBA8: before Qt 6.10 QRhi's readback returned BGRA8 with red and blue swapped.
bool WlShmTarget::readable(const QRhiTexture* texture) {
	return texture->format() == QRhiTexture::BGRA8;
}

// QRhi's own readback reads the whole texture into a new array every frame, which is then drawn into
// the buffer. At 4K that took ten times as long as this.
void WlShmTarget::read(QRhiCommandBuffer* commands, QRhiTexture* texture, QRect area) {
	withFramebuffer(commands, texture, [&, this](QOpenGLFunctions* gl) {
		// Whatever another renderer left here would write outside the buffer.
		auto pack = std::array<std::pair<GLenum, GLint>, 4> {{
		    {GL_PACK_ALIGNMENT, 4},
		    {PACK_ROW_LENGTH, this->mImage.width()},
		    {PACK_SKIP_ROWS, 0},
		    {PACK_SKIP_PIXELS, 0},
		}};
		const auto swapPack = [&] {
			for (auto& [name, value]: pack) {
				GLint old = 0;
				gl->glGetIntegerv(name, &old);
				gl->glPixelStorei(name, std::exchange(value, old));
			}
		};
		GLint packBuffer = 0;
		gl->glGetIntegerv(PIXEL_PACK_BUFFER_BINDING, &packBuffer);
		if (packBuffer) gl->glBindBuffer(PIXEL_PACK_BUFFER, 0);
		swapPack();

		const auto offset =
		    this->mImage.bytesPerLine() * area.y() + static_cast<qsizetype>(area.x()) * 4;
		auto* pixels =
		    this->mImage.bits() + offset; // NOLINT(cppcoreguidelines-pro-bounds-pointer-arithmetic)
		gl->glReadPixels(
		    area.x(),
		    area.y(),
		    area.width(),
		    area.height(),
		    BGRA,
		    GL_UNSIGNED_BYTE,
		    pixels
		);

		swapPack();
		if (packBuffer) gl->glBindBuffer(PIXEL_PACK_BUFFER, packBuffer);
	});
}

// NOLINTEND(misc-include-cleaner)

bool WlShmTarget::isCompatible(const WlBufferRequest& request) const {
	if (QSize(static_cast<int>(request.width), static_cast<int>(request.height)) != this->size()) {
		return false;
	}

	return std::ranges::find(request.shm.formats, this->format) != request.shm.formats.end();
}

WlBufferQSGTexture* WlShmTarget::createQsgTexture(QQuickWindow* /*window*/) const {
	return nullptr;
}
} // namespace qs::wayland::buffer::shm
