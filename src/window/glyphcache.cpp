#include "glyphcache.hpp"
#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>

#include <private/qdistancefield_p.h>
#include <private/qguiapplication_p.h>
#include <private/qsgadaptationlayer_p.h>
#include <private/qsgareaallocator_p.h>
#include <private/qsgcontext_p.h>
#include <private/qsgcontextplugin_p.h>
#include <private/qsgdefaultcontext_p.h>
#include <private/qsgdefaultrendercontext_p.h>
#include <private/qsgrhidistancefieldglyphcache_p.h>
#include <private/qtextengine_p.h>
#include <qcontainerfwd.h>
#include <qimage.h>
#include <qlist.h>
#include <qmath.h>
#include <qpa/qplatformintegration.h>
#include <qpainterpath.h>
#include <qplugin.h>
#include <qquickwindow.h>
#include <qrawfont.h>
#include <qsemaphore.h>
#include <qsize.h>
#include <qstring.h>
#include <qtenvironmentvariables.h>
#include <qthreadpool.h>
#include <qtmetamacros.h>
#include <qtversionchecks.h>
#include <qtypes.h>
#include <span>

// Qt only takes a scene graph context of ours, for its own render loops too, from a plugin.
class SceneGraphPlugin: public QSGContextPlugin {
	Q_OBJECT;
	Q_PLUGIN_METADATA(IID QSGContextFactoryInterface_iid FILE "glyphcache.json");

public:
	[[nodiscard]] QStringList keys() const override;
	[[nodiscard]] QSGContext* create(const QString& key) const override;
	[[nodiscard]] Flags flags(const QString& /*key*/) const override { return {}; }
};

namespace qs::window {

namespace {

using GlyphCache = QSGRhiDistanceFieldGlyphCache;

const QString BACKEND = QStringLiteral("dux"); // NOLINT
constexpr int ATLAS_WIDTH = 8192;
constexpr int MAX_SPARE_BYTES = 8 * 1024 * 1024;
// Fewer glyphs are not worth waking another thread for.
constexpr qsizetype GLYPHS_PER_WORKER = 8;

struct GlyphJob {
	glyph_t glyph;
	QSize size;
	QPainterPath path;
};

void useSingleAtlas(GlyphCache& cache);
void growAtlas(GlyphCache& cache);
QList<GlyphJob> takePending(GlyphCache& cache);

// Below, the members of the cache are parameters, as their types are private too.

// QSGAreaAllocator scatters glyphs over a wide or square area, and the texture spans them all.
// A second texture is no way out, Qt frees the wrong slots in it; see requestGlyphs().
template <typename Allocator>
void createAllocator(GlyphCache& cache, Allocator& allocator) {
	if (allocator) return;
	const auto limit = cache.maxTextureSize();
	if (limit < ATLAS_WIDTH) return;
	allocator = new QSGAreaAllocator(QSize(ATLAS_WIDTH, limit));
}

// Qt grows the texture by one row of glyphs at a time and uploads all of it twice each time;
// see resizeTexture().
template <typename Textures>
void growTextures(GlyphCache& cache, Textures& textures) {
	const auto limit = cache.maxTextureSize();
	for (auto& texture: textures) {
		const auto height = texture.size.height();
		auto& area = texture.allocatedArea;
		if (height <= 0 || area.height() <= height) continue;
		const auto spare = std::min(height / 2, MAX_SPARE_BYTES / area.width());
		area.setHeight(std::max(area.height(), std::min(height + spare, limit)));
	}
}

template <typename Pending, typename Data>
QList<GlyphJob> takeJobs(GlyphCache& cache, Pending& pending, Data glyphData) {
	auto jobs = QList<GlyphJob>();
	jobs.reserve(pending.size());
	for (auto i = 0; i < pending.size(); ++i) {
		const auto glyph = pending.at(i);
		auto& data = (cache.*glyphData)(glyph);
		const auto& coord = data.texCoord;
		// Evicted before it was drawn.
		if (coord.isNull()) continue;
		// Qt drops the outline once drawn, and doesn't take it again for an evicted glyph.
		if (data.path.isEmpty()) data.path = cache.referenceFont().pathForGlyph(glyph);
		jobs.append({
		    .glyph = glyph,
		    .size =
		        QSize(qCeil(coord.width + coord.xMargin * 2), qCeil(coord.height + coord.yMargin * 2)),
		    .path = std::exchange(data.path, QPainterPath()),
		});
	}
	pending.reset();
	return jobs;
}

// Only an explicit instantiation may name a private member. GCC 13 rejects local variables in
// these friends, so they only forward.
template <auto Allocator, auto Textures, auto Pending, auto Data>
struct PrivateAccess {
	friend void useSingleAtlas(GlyphCache& cache) { createAllocator(cache, cache.*Allocator); }
	friend void growAtlas(GlyphCache& cache) { growTextures(cache, cache.*Textures); }

	friend QList<GlyphJob> takePending(GlyphCache& cache) {
		return takeJobs(cache, cache.*Pending, Data);
	}
};

template struct PrivateAccess<
    &GlyphCache::m_areaAllocator,
    &GlyphCache::m_textures,
    &QSGDistanceFieldGlyphCache::m_pendingGlyphs,
    &QSGDistanceFieldGlyphCache::glyphData>;

// Shared with the workers, as one may start after the frame is done, or never.
struct Batch {
	QList<GlyphJob> jobs;
	QList<QDistanceField> fields;
	bool doubled = false;
	std::atomic<qsizetype> next = 0;
	QSemaphore done;

	void run() {
		const auto out = std::span(this->fields);
		for (auto i = this->next++; i < this->jobs.size(); i = this->next++) {
			const auto& job = this->jobs.at(i);
			out[i] = QDistanceField(job.size, job.path, job.glyph, this->doubled);
			this->done.release();
		}
	}
};

// Does the slow half of update(), which then finds nothing left to do, with up to three more
// threads.
void drawPending(GlyphCache& cache) {
	auto jobs = takePending(cache);
	if (jobs.isEmpty()) return;
	growAtlas(cache);

	const auto count = jobs.size();
	const auto batch = std::make_shared<Batch>();
	batch->jobs = std::move(jobs);
	batch->fields.resize(count);
	batch->doubled = cache.doubleGlyphResolution();

	// There is no pool once the application is closing.
	if (auto* pool = QThreadPool::globalInstance()) {
		auto wanted = std::min<qsizetype>(count / GLYPHS_PER_WORKER, 3);
		while (wanted > 0 && pool->tryStart([batch] { batch->run(); })) --wanted;
	}
	batch->run();
	batch->done.acquire(static_cast<int>(count));

	cache.storeGlyphs(batch->fields);
}

class RenderContext: public QSGDefaultRenderContext {
public:
	using QSGDefaultRenderContext::QSGDefaultRenderContext;

	QSGDistanceFieldGlyphCache* distanceFieldGlyphCache(const QRawFont& font, int quality) override {
		auto* cache = this->QSGDefaultRenderContext::distanceFieldGlyphCache(font, quality);
		// NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
		if (cache) useSingleAtlas(static_cast<GlyphCache&>(*cache));
		return cache;
	}

	void preprocess() override {
		const auto draw = [](const auto& caches) {
			for (auto* cache: caches) drawPending(static_cast<GlyphCache&>(*cache));
		};
		draw(this->m_glyphCaches);
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
		draw(this->m_staleGlyphCaches);
#endif
		this->QSGDefaultRenderContext::preprocess();
	}
};

class Context: public QSGDefaultContext {
public:
	QSGRenderContext* createRenderContext() override { return new RenderContext(this); }
};

} // namespace

void installGlyphCache() {
	// Asking for a backend, or lacking a GPU api, selects one that draws text in its own way.
	// Any named backend also stops Image from loading compressed textures (.ktx, .pkm, .astc).
	if (qEnvironmentVariableIsEmpty("QT_QUICK_BACKEND")
	    && qEnvironmentVariableIsEmpty("QMLSCENE_DEVICE")
	    && QQuickWindow::sceneGraphBackend().isEmpty()
	    && QGuiApplicationPrivate::platformIntegration()->hasCapability(
	        QPlatformIntegration::RhiBasedRendering
	    ))
	{
		QQuickWindow::setSceneGraphBackend(BACKEND);
	}

	// Load it now. Qt does so on first use without a lock, and an image thread may race the first
	// window, which then silently gets the default one.
	delete QSGContext::createTextureFactoryFromImage(QImage());
}

bool usesDefaultRenderer() {
	const auto backend = QQuickWindow::sceneGraphBackend();
	return backend.isEmpty() || backend == BACKEND;
}

} // namespace qs::window

QStringList SceneGraphPlugin::keys() const { return {qs::window::BACKEND}; }

QSGContext* SceneGraphPlugin::create(const QString& /*key*/) const {
	return new qs::window::Context();
}

Q_IMPORT_PLUGIN(SceneGraphPlugin)

#include "glyphcache.moc"
