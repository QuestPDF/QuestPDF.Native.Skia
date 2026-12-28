/*
 * Copyright 2016 Google Inc.
 *
 * Use of this source code is governed by a BSD-style license that can be
 * found in the LICENSE file.
 */

#include "modules/svg/include/SkSVGShape.h"

#include "include/core/SkPaint.h"  // IWYU pragma: keep
#include "include/core/SkPath.h"
#include "include/core/SkPoint.h"
#include "include/private/SkDebug.h"
#include "modules/svg/include/SkSVGAttribute.h"
#include "modules/svg/include/SkSVGRenderContext.h"
#include "modules/svg/include/SkSVGTypes.h"

class SkSVGNode;
enum class SkSVGTag;

// QuestPDF: the length of the outline. Curves are measured by their control points, so the result
// can be slightly too high.
static double outline_length(const SkPath& path) {
    double length = 0;
    SkPath::Iter iter(path, /*forceClose=*/false);
    while (const auto segment = iter.next()) {
        for (size_t i = 1; i < segment->fPoints.size(); ++i) {
            length += SkPoint::Distance(segment->fPoints[i - 1], segment->fPoints[i]);
        }
    }
    return length;
}

SkSVGShape::SkSVGShape(SkSVGTag t) : INHERITED(t) {}

void SkSVGShape::onRender(const SkSVGRenderContext& ctx) const {
    const auto fillType = ctx.presentationContext().fInherited.fFillRule->asFillType();

    const auto fillPaint = ctx.fillPaint(),
             strokePaint = ctx.strokePaint();

    // QuestPDF: the path is in the coordinates of the parent.
    const SkPath path = this->onAsPath(ctx);
    if (!ctx.spendWork(path.countPoints())) {
        return;
    }

    // TODO: this approach forces duplicate geometry resolution in onDraw(); refactor to avoid.
    if (fillPaint.has_value()) {
        this->onDraw(ctx.canvas(), ctx.lengthContext(), *fillPaint, fillType);
    }

    if (strokePaint.has_value()) {
        // Dashes are counted in local coordinates. When the scale is zero, nothing is visible.
        const bool isDashed = strokePaint->getPathEffect() != nullptr;
        const SkScalar scale = this->transform().getMinScale();
        if (!isDashed || (scale > 0 && ctx.spendDashes(outline_length(path) / scale))) {
            this->onDraw(ctx.canvas(), ctx.lengthContext(), *strokePaint, fillType);
        }
    }
}

void SkSVGShape::appendChild(sk_sp<SkSVGNode>) {
    SkDEBUGF("cannot append child nodes to an SVG shape.\n");
}
