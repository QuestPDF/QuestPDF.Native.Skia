/*
 * Copyright 2016 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#ifndef SkSVGRenderContext_DEFINED
#define SkSVGRenderContext_DEFINED

#include "include/core/SkFontMgr.h"
#include "include/core/SkFourByteTag.h"
#include "include/core/SkImage.h"
#include "include/core/SkM44.h"
#include "include/core/SkPath.h"
#include "include/core/SkRect.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkScalar.h"
#include "include/core/SkSize.h"
#include "include/core/SkString.h"
#include "include/core/SkTypes.h"
#include "include/pathops/SkPathOps.h"
#include "modules/skshaper/include/SkShaper.h"
#include "modules/skshaper/include/SkShaper_factory.h"
#include "modules/svg/include/SkSVGAttribute.h"
#include "modules/svg/include/SkSVGIDMapper.h"
#include "modules/svg/include/SkSVGNode.h"
#include "modules/svg/include/SkSVGTypes.h"
#include "src/core/SkTHash.h"
#include "src/core/SkTLazy.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

class SkCanvas;
class SkImageFilter;
class SkPaint;
namespace skresources { class ResourceProvider; }

class SK_API SkSVGLengthContext {
public:
    SkSVGLengthContext(const SkSize& viewport, SkScalar dpi = 90)
        : fViewport(viewport), fDPI(dpi) {}

    enum class LengthType {
        kHorizontal,
        kVertical,
        kOther,
    };

    const SkSize& viewPort() const { return fViewport; }
    void setViewPort(const SkSize& viewport) { fViewport = viewport; }

    SkScalar resolve(const SkSVGLength&, LengthType) const;
    SkRect   resolveRect(const SkSVGLength& x, const SkSVGLength& y,
                         const SkSVGLength& w, const SkSVGLength& h) const;

private:
    SkSize   fViewport;
    SkScalar fDPI;
};

struct SK_API SkSVGPresentationContext {
    SkSVGPresentationContext();
    SkSVGPresentationContext(const SkSVGPresentationContext&)            = default;
    SkSVGPresentationContext& operator=(const SkSVGPresentationContext&) = default;

    const skia_private::THashMap<SkString, SkSVGColorType>* fNamedColors = nullptr;

    // Inherited presentation attributes, computed for the current node.
    SkSVGPresentationAttributes fInherited;
};

class SK_API SkSVGRenderContext {
public:
    // Captures data required for object bounding box resolution.
    struct OBBScope {
        const SkSVGNode*          fNode;
        const SkSVGRenderContext* fCtx;
    };

    SkSVGRenderContext(SkCanvas*,
                       const sk_sp<SkFontMgr>&,
                       const sk_sp<skresources::ResourceProvider>&,
                       const SkSVGIDMapper&,
                       const SkSVGLengthContext&,
                       const SkSVGPresentationContext&,
                       const OBBScope&,
                       const sk_sp<SkShapers::Factory>&);
    SkSVGRenderContext(const SkSVGRenderContext&);
    SkSVGRenderContext(const SkSVGRenderContext&, SkCanvas*);
    // Establish a new OBB scope.  Normally used when entering a node's render scope.
    SkSVGRenderContext(const SkSVGRenderContext&, const SkSVGNode*);
    ~SkSVGRenderContext();

    const SkSVGLengthContext& lengthContext() const { return *fLengthContext; }
    SkSVGLengthContext* writableLengthContext() { return fLengthContext.writable(); }

    const SkSVGPresentationContext& presentationContext() const { return *fPresentationContext; }

    SkCanvas* canvas() const { return fCanvas; }
    void saveOnce();

    enum ApplyFlags {
        kLeaf = 1 << 0, // the target node doesn't have descendants
    };
    void applyPresentationAttributes(const SkSVGPresentationAttributes&, uint32_t flags);

    class BorrowedNode;

    // QuestPDF: a tiny SVG from an untrusted source can describe a drawing which needs hours,
    // gigabytes of memory, or more stack than the thread has. The limits stop such drawings after
    // about 10-35 seconds in the worst cases measured (A4 at 288 DPI). They are not meant to be
    // exact. When any limit is exceeded, nothing more is drawn, and
    // SkSVGDOM::render() returns false.
    struct Limits {
        // Elements are drawn recursively, so nested elements and chains of references are limited
        // to never exceed the size of the thread stack.
        static constexpr int kMaxDepth = 320;
        static constexpr int kPatternDepth = 32;  // a pattern is a picture, also drawn recursively
        static constexpr int kMaxFilterEffects = 100;

        // Raster backends allocate a bitmap of the canvas size for every open layer.
        static constexpr int kMaxOpenLayers = 20;

        // One unit is about a point of a path, a character or a dash. For comparison, a city map
        // with 17'000 buildings needs about 1 million units.
        static constexpr int64_t kMaxWork = 5'000'000;
        static constexpr int64_t kElementWork = 25;
        static constexpr int64_t kLayerWork = 2'000;  // also a use of a gradient or a pattern

        // One unit is a filter effect which covers the whole canvas. Small ones are much faster.
        static constexpr int kMaxFilterWork = 1'000;

        static constexpr int64_t kMaxImagePixels = 150'000'000;  // the same as for a single image
    };

    // State of a single drawing operation, shared by all of its contexts. It is never stored in
    // the SVG nodes: the same SkSVGDOM can be drawn by many threads at the same time.
    struct DrawingState {
        const BorrowedNode* fLastBorrowedNode = nullptr;

        bool    fLimitExceeded = false;
        int     fDepth = 0;
        int     fOpenLayers = 0;
        int64_t fRemainingWork = Limits::kMaxWork;
        double  fRemainingFilterWork = Limits::kMaxFilterWork;
        int64_t fRemainingImagePixels = Limits::kMaxImagePixels;

        skia_private::THashMap<SkString, sk_sp<SkImage>> fImages;
    };

    // Tracks the drawing depth, and counts the visited elements. Evaluates to false when the drawing
    // should not continue.
    // The cost should be higher than 1 for operations which use a lot of the stack.
    class DepthScope {
    public:
        explicit DepthScope(const SkSVGRenderContext& ctx, int cost = 1)
                : fState(ctx.fDrawingState), fCost(cost) {
            fState->fDepth += fCost;
            if (fState->fDepth > Limits::kMaxDepth) {
                ctx.exceedLimit();
            }
            ctx.spendWork(Limits::kElementWork);
        }
        ~DepthScope() { fState->fDepth -= fCost; }

        explicit operator bool() const { return !fState->fLimitExceeded; }

    private:
        DepthScope(const DepthScope&)            = delete;
        DepthScope& operator=(const DepthScope&) = delete;

        DrawingState* fState;
        const int     fCost;
    };

    bool limitExceeded() const { return fDrawingState->fLimitExceeded; }

    // The methods below return false when a limit is exceeded, and the drawing should stop.
    bool exceedLimit() const { fDrawingState->fLimitExceeded = true; return false; }
    bool spendWork(int64_t work) const;
    // The bounds are in local coordinates. Slow effects have a higher cost than 1.
    bool spendFilter(const SkImageFilter*, const SkRect& bounds, double effectCost) const;
    // A dashed stroke of the given length, in local coordinates.
    bool spendDashes(double length) const;

    // Limited version of the canvas method. The layer is restored in the destructor.
    bool saveLayer(const SkRect* bounds, const SkPaint*);

    // Boolean operation, or an empty result when it fails or needs too much work.
    std::optional<SkPath> combinePaths(const SkPath&, const SkPath&, SkPathOp) const;

    // Images are decoded once for the whole drawing, and the total number of pixels is limited.
    using ImageDecoder = sk_sp<SkImage> (*)(const sk_sp<skresources::ResourceProvider>&,
                                            const SkSVGIRI&);
    sk_sp<SkImage> loadImage(const SkSVGIRI&, ImageDecoder) const;

    // Scoped reference to a node. The node cannot be borrowed again by the same drawing operation
    // until this object is destroyed. Borrowed nodes form a list, from the last to the first one.
    class BorrowedNode {
    public:
        BorrowedNode(const SkSVGRenderContext& ctx, const SkSVGNode* node)
                : fDepthScope(ctx)
                , fState(ctx.fDrawingState)
                , fPrevious(fState->fLastBorrowedNode)
                , fNode(fDepthScope && !IsBorrowed(fPrevious, node) ? node : nullptr) {
            fState->fLastBorrowedNode = this;
        }

        ~BorrowedNode() {
            SkASSERT(fState->fLastBorrowedNode == this);
            fState->fLastBorrowedNode = fPrevious;
        }

        const SkSVGNode* get() const { return fNode; }
        const SkSVGNode* operator->() const { return fNode; }
        const SkSVGNode& operator*() const { return *fNode; }

        explicit operator bool() const { return !!fNode; }

    private:
        // noncopyable
        BorrowedNode(const BorrowedNode&)      = delete;
        BorrowedNode& operator=(BorrowedNode&) = delete;

        static bool IsBorrowed(const BorrowedNode* last, const SkSVGNode* node) {
            for (; last; last = last->fPrevious) {
                if (last->fNode == node) {
                    return true;
                }
            }
            return false;
        }

        DepthScope          fDepthScope;
        DrawingState*       fState;
        const BorrowedNode* fPrevious;
        const SkSVGNode*    fNode;
    };

    // Note: the node cannot be found again for the lifetime of the returned value
    // (effectively breaks reference cycles, assuming appropriate return value scoping).
    BorrowedNode findNodeById(const SkSVGIRI&) const;

    std::optional<SkPaint> fillPaint() const;
    std::optional<SkPaint> strokePaint() const;

    SkSVGColorType resolveSvgColor(const SkSVGColor&) const;

    // The local computed clip path (not inherited).
    const SkPath* clipPath() const { return SkOptAddressOrNull(fClipPath); }

    const sk_sp<skresources::ResourceProvider>& resourceProvider() const {
        return fResourceProvider;
    }

    sk_sp<SkFontMgr> fontMgr() const {
        // It is probably an oversight to try to render <text> without having set the SkFontMgr.
        // We will assert this in debug mode, but fallback to an empty fontmgr in release builds.
        SkASSERT(fFontMgr);
        return fFontMgr ? fFontMgr : SkFontMgr::RefEmpty();
    }

    // Returns the translate/scale transformation required to map into the current OBB scope,
    // with the specified units.
    struct OBBTransform {
        SkV2 offset, scale;
    };
    OBBTransform transformForCurrentOBB(SkSVGObjectBoundingBoxUnits) const;

    SkRect resolveOBBRect(const SkSVGLength& x, const SkSVGLength& y,
                          const SkSVGLength& w, const SkSVGLength& h,
                          SkSVGObjectBoundingBoxUnits) const;

    const OBBScope& currentOBBScope() const { return fOBBScope; }

    std::unique_ptr<SkShaper> makeShaper() const {
        SkASSERT(fTextShapingFactory);
        return fTextShapingFactory->makeShaper(this->fontMgr());
    }

    std::unique_ptr<SkShaper::BiDiRunIterator> makeBidiRunIterator(const char* utf8,
                                                                   size_t utf8Bytes,
                                                                   uint8_t bidiLevel) const {
        SkASSERT(fTextShapingFactory);
        return fTextShapingFactory->makeBidiRunIterator(utf8, utf8Bytes, bidiLevel);
    }

    std::unique_ptr<SkShaper::ScriptRunIterator> makeScriptRunIterator(const char* utf8,
                                                                       size_t utf8Bytes) const {
        SkASSERT(fTextShapingFactory);
        constexpr SkFourByteTag unknownScript = SkSetFourByteTag('Z', 'z', 'z', 'z');
        return fTextShapingFactory->makeScriptRunIterator(utf8, utf8Bytes, unknownScript);
    }

private:
    // Stack-only
    void* operator new(size_t)                               = delete;
    void* operator new(size_t, void*)                        = delete;
    SkSVGRenderContext& operator=(const SkSVGRenderContext&) = delete;

    // Continues the drawing operation described by the provided state.
    SkSVGRenderContext(SkCanvas*,
                       const sk_sp<SkFontMgr>&,
                       const sk_sp<skresources::ResourceProvider>&,
                       const SkSVGIDMapper&,
                       const SkSVGLengthContext&,
                       const SkSVGPresentationContext&,
                       const OBBScope&,
                       const sk_sp<SkShapers::Factory>&,
                       DrawingState*);

    void applyOpacity(SkScalar opacity, uint32_t flags, bool hasFilter);
    void applyFilter(const SkSVGFuncIRI&);
    void applyClip(const SkSVGFuncIRI&);
    void applyMask(const SkSVGFuncIRI&);

    std::optional<SkPaint> commonPaint(const SkSVGPaint&, float opacity) const;

    const sk_sp<SkFontMgr>&                       fFontMgr;
    const sk_sp<SkShapers::Factory>&              fTextShapingFactory;
    const sk_sp<skresources::ResourceProvider>&   fResourceProvider;
    const SkSVGIDMapper&                          fIDMapper;
    SkTCopyOnFirstWrite<SkSVGLengthContext>       fLengthContext;
    SkTCopyOnFirstWrite<SkSVGPresentationContext> fPresentationContext;
    SkCanvas*                                     fCanvas;
    // The save count on 'fCanvas' at construction time.
    // A restoreToCount() will be issued on destruction.
    int                                           fCanvasSaveCount;

    // clipPath, if present for the current context (not inherited).
    std::optional<SkPath>                         fClipPath;

    // Deferred opacity optimization for leaf nodes.
    float                                         fDeferredPaintOpacity = 1;

    // Current object bounding box scope.
    const OBBScope                                fOBBScope;

    // Not empty only in the outermost context, which starts the drawing operation.
    const std::unique_ptr<DrawingState>           fOwnDrawingState;
    DrawingState* const                           fDrawingState;

    // Layers opened by this context. Restored in the destructor.
    int                                           fOpenLayers = 0;
};

#endif // SkSVGRenderContext_DEFINED
