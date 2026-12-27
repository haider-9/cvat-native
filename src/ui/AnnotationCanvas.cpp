#include "cvatnative/ui/AnnotationCanvas.h"

#include "cvatnative/annotation/Geometry.h"
#include "cvatnative/ui/AnnotationItems.h"
#include "cvatnative/ui/MiniMap.h"

#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
#include <QGraphicsPixmapItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QGraphicsSimpleTextItem>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainterPath>
#include <QScrollBar>
#include <QWheelEvent>
#include <QtMath>

#include <algorithm>
#include <cmath>

namespace cvat {

namespace {
// Cursor for a resize handle: corners are diagonal, edge midpoints are straight.
Qt::CursorShape cursorForHandle(int handle)
{
    switch (handle) {
    case 0:
    case 2: return Qt::SizeFDiagCursor;
    case 1:
    case 3: return Qt::SizeBDiagCursor;
    case 4:
    case 6: return Qt::SizeVerCursor;
    case 5:
    case 7: return Qt::SizeHorCursor;
    default: return Qt::SizeFDiagCursor; // polygon vertices
    }
}
} // namespace

AnnotationCanvas::AnnotationCanvas(QWidget* parent)
    : QGraphicsView(parent),
      scene_(new QGraphicsScene(this))
{
    setScene(scene_);
    setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing |
                   QPainter::SmoothPixmapTransform);
    setTransformationAnchor(QGraphicsView::NoAnchor);
    setResizeAnchor(QGraphicsView::AnchorViewCenter);
    setDragMode(QGraphicsView::NoDrag);
    setBackgroundBrush(QColor(38, 40, 43));
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);

    background_ = new QGraphicsPixmapItem;
    background_->setZValue(-1000);
    background_->setTransformationMode(Qt::SmoothTransformation);
    scene_->addItem(background_);

    // Guides are scene items so they stay 1 px wide at any zoom. They are not
    // selectable or movable and do not accept mouse input, so they never
    // intercept the pointer.
    auto makeGuide = [this]() {
        auto* line = new QGraphicsLineItem;
        QPen pen(QColor(230, 30, 30));
        pen.setWidth(1);
        pen.setCosmetic(true);
        line->setPen(pen);
        line->setZValue(900);
        line->setVisible(false);
        scene_->addItem(line);
        return line;
    };
    crosshairH_ = makeGuide();
    crosshairV_ = makeGuide();

    // Parented to the canvas, not the viewport: the viewport scrolls its child
    // widgets along with the image, which would carry the minimap away.
    miniMap_ = new MiniMap(this);
    miniMap_->hide();
    connect(miniMap_, &MiniMap::panRequested, this, [this](const QPointF& imagePoint) {
        centerOn(imagePoint);
        updateMiniMap();
    });

    connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, [this]() { updateCrosshair(); updateMiniMap(); });
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() { updateCrosshair(); updateMiniMap(); });
    connect(this, &AnnotationCanvas::zoomChanged, this, [this]() { updateSceneRect(); updateCrosshair(); updateMiniMap(); });
}

void AnnotationCanvas::setModel(AnnotationModel* model)
{
    if (model_) {
        disconnect(model_, nullptr, this, nullptr);
    }
    model_ = model;
    if (!model_) {
        refreshItems();
        return;
    }
    connect(model_, &AnnotationModel::changed, this, &AnnotationCanvas::refreshItems);
    connect(model_, &AnnotationModel::selectionChanged, this,
            &AnnotationCanvas::updateSelectionVisuals);
    refreshItems();
}

void AnnotationCanvas::setFrameImage(const QImage& image)
{
    setSuggestionBoxes({});
    frame_ = image;
    if (image.isNull()) {
        background_->setPixmap(QPixmap());
        return;
    }
    background_->setPixmap(QPixmap::fromImage(image));
    updateSceneRect();
    miniMap_->setFrame(image);
    if (firstImage_) {
        firstImage_ = false;
        fitToView();
    }
    emit statusMessage(QStringLiteral("%1 × %2").arg(image.width()).arg(image.height()));
}

void AnnotationCanvas::setSuggestionBoxes(const QVector<QRectF>& boxes)
{
    for (auto* item : suggestionItems_) delete item;
    suggestionItems_.clear();
    QPen pen(QColor(QStringLiteral("#f59e0b")), 2, Qt::DashLine);
    pen.setCosmetic(true);
    for (const auto& box : boxes) {
        auto* item = scene_->addRect(box, pen);
        item->setZValue(10000);
        item->setAcceptedMouseButtons(Qt::NoButton);
        suggestionItems_.append(item);
    }
}

void AnnotationCanvas::setTool(CanvasTool tool)
{
    clearPendingCreation();
    clearTemplatePlacement();
    if (tool_ == CanvasTool::AutoAnnotate || tool == CanvasTool::AutoAnnotate) {
        interaction_ = Interaction::None;
        interactionBeforePan_ = Interaction::None;
    }
    tool_ = tool;
    switch (tool_) {
    case CanvasTool::Select:
        setCursor(areaSelectionEnabled_ ? Qt::CrossCursor : Qt::ArrowCursor);
        break;
    case CanvasTool::Rectangle:
        setCursor(Qt::CrossCursor);
        emit statusMessage(QStringLiteral("Click to place first corner of rectangle (Esc to cancel)"));
        break;
    default:
        setCursor(Qt::CrossCursor);
        break;
    }
    updateCrosshair();
}

void AnnotationCanvas::setActiveLabel(int labelId)
{
    activeLabel_ = labelId;
}

void AnnotationCanvas::setAreaSelectionEnabled(bool enabled)
{
    if (areaSelectionEnabled_ == enabled) {
        return;
    }
    areaSelectionEnabled_ = enabled;
    if (!enabled && interaction_ == Interaction::SelectArea) {
        clearPendingCreation();
        interaction_ = Interaction::None;
    }
    setCursor(enabled ? Qt::CrossCursor
                      : (tool_ == CanvasTool::Select ? Qt::ArrowCursor : Qt::CrossCursor));
    emit statusMessage(enabled
        ? QStringLiteral("Area selection on — drag a rectangle to select labels (Ctrl to add)")
        : QStringLiteral("Area selection off"));
}

QSet<QString> AnnotationCanvas::shapesInsideRect(const QRectF& rect) const
{
    QSet<QString> keys;
    if (!model_ || rect.isEmpty()) {
        return keys;
    }
    // Match CVAT's region selector: a shape is selected when the selection
    // rectangle fully contains its bounding box. Tags have no geometry here.
    for (const auto& visible : model_->visibleShapes()) {
        if (rect.contains(Geometry::shapeBounds(visible.shape).toRectF())) {
            keys.insert(visible.key);
        }
    }
    return keys;
}

void AnnotationCanvas::selectShapesInRect(const QRectF& rect, bool additive)
{
    if (!model_) {
        return;
    }
    QSet<QString> keys = shapesInsideRect(rect);
    if (additive) {
        keys.unite(model_->selection());
    }
    model_->setSelection(keys);
    emit statusMessage(QStringLiteral("Selected %1 label(s) inside the area").arg(keys.size()));
}

void AnnotationCanvas::finishAreaSelection(const QPointF& end)
{
    const QRectF rect = QRectF(creationStart_, end).normalized();
    clearPendingCreation();
    interaction_ = Interaction::None;
    setCursor(areaSelectionEnabled_ ? Qt::CrossCursor : Qt::ArrowCursor);
    if (rect.width() < 3.0 || rect.height() < 3.0) {
        emit statusMessage(QStringLiteral("Selection area is too small"));
        return;
    }
    selectShapesInRect(rect, areaSelectionAdditive_);
}

bool AnnotationCanvas::isPlacingTemplate() const
{
    return interaction_ == Interaction::PlaceTemplate;
}

void AnnotationCanvas::startTemplatePlacement(const CopiedTemplate& tmpl)
{
    startGroupPlacement({tmpl});
}

void AnnotationCanvas::startGroupPlacement(const QVector<CopiedTemplate>& items)
{
    clearPendingCreation();
    clearTemplatePlacement();
    for (const auto& item : items) {
        if (item.valid) {
            templates_.push_back(item);
        }
    }
    if (templates_.isEmpty()) {
        return;
    }
    // Placement uses each template's own label id. Do not touch activeLabel_:
    // the class chosen for the next drawn shape must survive a paste.
    interaction_ = Interaction::PlaceTemplate;
    setCursor(Qt::CrossCursor);

    const QPoint mousePos = mapFromGlobal(QCursor::pos());
    const QPointF scenePos = (viewport()->rect().contains(mousePos))
        ? mapToScene(mousePos)
        : mapToScene(viewport()->rect().center());
    updateTemplatePreview(scenePos);
}

void AnnotationCanvas::cancelTemplatePlacement()
{
    clearTemplatePlacement();
    interaction_ = Interaction::None;
    setCursor(tool_ == CanvasTool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    emit statusMessage(QStringLiteral("Placement cancelled"));
}

void AnnotationCanvas::clearTemplatePlacement()
{
    clearTemplatePreview();
    templates_.clear();
    if (interaction_ == Interaction::PlaceTemplate) {
        interaction_ = Interaction::None;
    }
}

void AnnotationCanvas::clearTemplatePreview()
{
    for (auto* item : templatePreviewItems_) {
        scene_->removeItem(item);
        delete item;
    }
    templatePreviewItems_.clear();
    if (templateBadgeBg_) {
        scene_->removeItem(templateBadgeBg_);
        delete templateBadgeBg_;
        templateBadgeBg_ = nullptr;
    }
    if (templateBadgeText_) {
        scene_->removeItem(templateBadgeText_);
        delete templateBadgeText_;
        templateBadgeText_ = nullptr;
    }
}

void AnnotationCanvas::updateTemplatePreview(const QPointF& center)
{
    if (interaction_ != Interaction::PlaceTemplate || templates_.isEmpty()) {
        return;
    }

    // Create one preview item per shape the first time, then only move them.
    if (templatePreviewItems_.size() != templates_.size()) {
        for (auto* item : templatePreviewItems_) {
            scene_->removeItem(item);
            delete item;
        }
        templatePreviewItems_.clear();
        for (const auto& t : templates_) {
            QPen pen(t.color, 2, Qt::DashLine);
            pen.setCosmetic(true);
            const QColor fill(t.color.red(), t.color.green(), t.color.blue(), 55);
            QGraphicsItem* item = nullptr;
            if (t.shapeType == QStringLiteral("rectangle") || t.shapeType == QStringLiteral("ellipse")) {
                item = scene_->addRect(QRectF(), pen, fill);
            } else {
                item = scene_->addPath(QPainterPath(), pen, fill);
            }
            item->setZValue(20000);
            templatePreviewItems_.push_back(item);
        }
    }

    QRectF bounds;
    for (int i = 0; i < templates_.size(); ++i) {
        const CopiedTemplate& t = templates_[i];
        const QPointF c = center + t.offset;
        const QRectF rect(c.x() - t.width / 2.0, c.y() - t.height / 2.0, t.width, t.height);
        bounds |= rect;

        QGraphicsItem* item = templatePreviewItems_[i];
        if (auto* rectItem = qgraphicsitem_cast<QGraphicsRectItem*>(item)) {
            rectItem->setRect(rect);
        } else if (auto* pathItem = qgraphicsitem_cast<QGraphicsPathItem*>(item)) {
            QPainterPath path;
            if (!t.relativePoints.isEmpty()) {
                path.moveTo(c.x() + t.relativePoints[0], c.y() + t.relativePoints[1]);
                for (int p = 2; p + 1 < t.relativePoints.size(); p += 2) {
                    path.lineTo(c.x() + t.relativePoints[p], c.y() + t.relativePoints[p + 1]);
                }
                path.closeSubpath();
            }
            pathItem->setPath(path);
        }
    }

    const CopiedTemplate& first = templates_.first();
    const QString badgeStr = templates_.size() == 1
        ? QStringLiteral("%1 · %2 × %3 px")
              .arg(first.labelName)
              .arg(static_cast<int>(std::round(first.width)))
              .arg(static_cast<int>(std::round(first.height)))
        : QStringLiteral("%1 annotations").arg(templates_.size());

    if (!templateBadgeText_) {
        templateBadgeText_ = scene_->addSimpleText(badgeStr);
        templateBadgeText_->setZValue(20002);
        QFont f = templateBadgeText_->font();
        f.setPixelSize(11);
        f.setBold(true);
        templateBadgeText_->setFont(f);
        templateBadgeText_->setBrush(Qt::white);
    } else {
        templateBadgeText_->setText(badgeStr);
    }

    if (!templateBadgeBg_) {
        templateBadgeBg_ = scene_->addRect(QRectF());
        templateBadgeBg_->setZValue(20001);
        templateBadgeBg_->setBrush(QColor(15, 23, 42, 225));
        templateBadgeBg_->setPen(QPen(first.color, 1));
    }

    const QRectF tRect = templateBadgeText_->boundingRect();
    const double badgeW = tRect.width() + 12;
    const double badgeH = tRect.height() + 4;
    const double badgeX = bounds.center().x() - badgeW / 2.0;
    const double badgeY = bounds.bottom() + 6;
    templateBadgeBg_->setRect(badgeX, badgeY, badgeW, badgeH);
    templateBadgeText_->setPos(badgeX + 6, badgeY + 2);
}

void AnnotationCanvas::placeTemplateAt(const QPointF& pos)
{
    if (!model_ || templates_.isEmpty()) {
        clearTemplatePlacement();
        return;
    }

    // Build every shape before clearing the placement state.
    const QVector<CopiedTemplate> templates = templates_;
    QVector<cvat::Shape> shapes;
    for (const auto& t : templates) {
        const QPointF c = pos + t.offset;
        cvat::Shape shape;
        shape.labelId = t.labelId;
        shape.type = t.shapeType;
        shape.frame = model_->currentFrame();
        shape.attributes = t.attributes;
        shape.occluded = t.occluded;
        shape.rotation = t.rotation;
        shape.zOrder = model_->nextZOrder() + static_cast<int>(shapes.size());

        if (shape.type == QStringLiteral("rectangle") || shape.type == QStringLiteral("ellipse") ||
            shape.type == QStringLiteral("mask")) {
            const double left = c.x() - t.width / 2.0;
            const double top = c.y() - t.height / 2.0;
            shape.points = {left, top, left + t.width, top + t.height};
        } else {
            for (int i = 0; i + 1 < t.relativePoints.size(); i += 2) {
                shape.points.push_back(c.x() + t.relativePoints[i]);
                shape.points.push_back(c.y() + t.relativePoints[i + 1]);
            }
        }
        shapes.push_back(shape);
    }

    clearTemplatePlacement();
    // One call, so the whole placement is a single undo step.
    model_->addShapes(shapes);

    setTool(CanvasTool::Select);
    emit toolChanged(CanvasTool::Select);
    if (templates.size() == 1) {
        emit statusMessage(QStringLiteral("Placed %1 [%2 × %3 px]")
                               .arg(templates.first().labelName)
                               .arg(static_cast<int>(std::round(templates.first().width)))
                               .arg(static_cast<int>(std::round(templates.first().height))));
    } else {
        emit statusMessage(QStringLiteral("Placed %1 annotations").arg(templates.size()));
    }
    emit shapeCreated(model_->selection().isEmpty() ? QString() : *model_->selection().begin());
}

void AnnotationCanvas::refreshItems()
{
    for (auto* item : items_) {
        scene_->removeItem(item);
        delete item;
    }
    items_.clear();
    if (!model_) {
        return;
    }
    for (const auto& visible : model_->visibleShapes()) {
        QColor color(QStringLiteral("#4c9aff"));
        QString name;
        if (const Label* label = model_->label(visible.shape.labelId)) {
            color = QColor(label->color);
            name = label->name;
        }
        auto* item = new AnnotationItem(visible.key, visible.shape, color, name);
        item->setSelected(model_->selection().contains(visible.key));
        scene_->addItem(item);
        items_.push_back(item);
    }
}

void AnnotationCanvas::updateSelectionVisuals()
{
    if (!model_) {
        return;
    }
    const auto selected = model_->selection();
    for (auto* item : items_) {
        item->setSelected(selected.contains(item->key()));
        item->update();
    }
}

AnnotationItem* AnnotationCanvas::annotationAt(const QPointF& scenePosition) const
{
    for (const QString& key : hitCandidates(scenePosition)) {
        if (AnnotationItem* item = itemForKey(key)) {
            return item;
        }
    }
    return nullptr;
}

QVector<QString> AnnotationCanvas::hitCandidates(const QPointF& scenePosition) const
{
    if (!model_) {
        return {};
    }
    return model_->hitCandidates(scenePosition.x(), scenePosition.y(),
                                 4.0 / std::max(0.05, zoom()));
}

AnnotationItem* AnnotationCanvas::itemForKey(const QString& key) const
{
    for (auto* item : items_) {
        if (item->key() == key) {
            return item;
        }
    }
    return nullptr;
}

AnnotationItem* AnnotationCanvas::handleItemAt(const QPointF& scenePosition, int* handle) const
{
    if (!model_) {
        return nullptr;
    }
    const auto& selection = model_->selection();
    if (selection.isEmpty()) {
        return nullptr;
    }
    const double tolerance = 10.0 / std::max(0.05, zoom());
    for (auto* item : items_) {
        if (!selection.contains(item->key())) {
            continue;
        }
        const int found = item->handleAt(item->mapFromScene(scenePosition), tolerance);
        if (found >= 0) {
            if (handle) {
                *handle = found;
            }
            return item;
        }
    }
    return nullptr;
}

cvat::Shape AnnotationCanvas::shapeAtScenePoint(const QPointF& point) const
{
    if (!model_) {
        return {};
    }
    for (const auto& visible : model_->visibleShapes()) {
        if (Geometry::hitTest(visible.shape, point.x(), point.y(), 2.0)) {
            return visible.shape;
        }
    }
    return {};
}

void AnnotationCanvas::updateRectanglePreview(const QPointF& start, const QPointF& end,
                                              bool forSelection)
{
    const QRectF rect = QRectF(start, end).normalized();
    QColor color(forSelection ? QColor(64, 220, 255) : QColor(255, 196, 0));
    if (!forSelection && model_) {
        if (const Label* lbl = model_->label(activeLabel_)) {
            color = QColor(lbl->color);
        }
    }
    if (!rectanglePreview_) {
        QPen pen(color, 2, Qt::DashLine);
        pen.setCosmetic(true);
        rectanglePreview_ = scene_->addRect(rect, pen,
                                            QColor(color.red(), color.green(), color.blue(), 35));
        rectanglePreview_->setZValue(10000);
    } else {
        rectanglePreview_->setRect(rect);
    }

    const QString dimText = QStringLiteral("%1 × %2 px")
        .arg(static_cast<int>(std::round(rect.width())))
        .arg(static_cast<int>(std::round(rect.height())));

    if (!rectangleBadgeText_) {
        rectangleBadgeText_ = scene_->addSimpleText(dimText);
        rectangleBadgeText_->setZValue(10002);
        QFont f = rectangleBadgeText_->font();
        f.setPixelSize(11);
        f.setBold(true);
        rectangleBadgeText_->setFont(f);
        rectangleBadgeText_->setBrush(Qt::white);
    } else {
        rectangleBadgeText_->setText(dimText);
    }

    if (!rectangleBadgeBg_) {
        rectangleBadgeBg_ = scene_->addRect(QRectF());
        rectangleBadgeBg_->setZValue(10001);
        rectangleBadgeBg_->setBrush(QColor(15, 23, 42, 220));
        rectangleBadgeBg_->setPen(QPen(color, 1));
    }

    const QRectF tRect = rectangleBadgeText_->boundingRect();
    const double badgeW = tRect.width() + 10;
    const double badgeH = tRect.height() + 4;
    const double badgeX = rect.center().x() - badgeW / 2.0;
    const double badgeY = rect.bottom() + 4;
    rectangleBadgeBg_->setRect(badgeX, badgeY, badgeW, badgeH);
    rectangleBadgeText_->setPos(badgeX + 5, badgeY + 2);

    if (tool_ == CanvasTool::AutoAnnotate) {
        emit statusMessage(QStringLiteral("Detection area: %1").arg(dimText));
    } else if (forSelection) {
        emit statusMessage(QStringLiteral("Area select: %1 — %2 label(s) inside")
                               .arg(dimText)
                               .arg(shapesInsideRect(rect).size()));
    } else {
        emit statusMessage(QStringLiteral("Rectangle: %1 — click opposite corner to finish (Esc to cancel)").arg(dimText));
    }
}

void AnnotationCanvas::createRectangle(const QPointF& start, const QPointF& end)
{
    const QRectF rect = QRectF(start, end).normalized();
    if (rect.width() < 3.0 || rect.height() < 3.0) {
        emit statusMessage(QStringLiteral("Rectangle is too small"));
        return;
    }
    if (!model_ || activeLabel_ <= 0) {
        emit statusMessage(QStringLiteral("Select a label before drawing"));
        return;
    }
    cvat::Shape shape;
    shape.labelId = activeLabel_;
    shape.type = QStringLiteral("rectangle");
    shape.points = {rect.left(), rect.top(), rect.right(), rect.bottom()};
    shape.frame = model_->currentFrame();
    shape.zOrder = model_->nextZOrder();
    model_->addShape(shape);
    emit statusMessage(QStringLiteral("Created rectangle: %1 × %2 px")
        .arg(static_cast<int>(std::round(rect.width())))
        .arg(static_cast<int>(std::round(rect.height()))));
    emit shapeCreated(model_->selection().isEmpty() ? QString() : *model_->selection().begin());
}

void AnnotationCanvas::updatePolygonPreview(const QPointF& cursor)
{
    if (pendingPoints_.isEmpty()) {
        return;
    }
    QPainterPath path;
    path.moveTo(pendingPoints_.first());
    for (qsizetype i = 1; i < pendingPoints_.size(); ++i) {
        path.lineTo(pendingPoints_[i]);
    }
    path.lineTo(cursor);
    if (!polygonPreview_) {
        QPen pen(QColor(255, 196, 0));
        pen.setCosmetic(true);
        pen.setStyle(Qt::DashLine);
        polygonPreview_ = scene_->addPath(path, pen);
        polygonPreview_->setZValue(10000);
    } else {
        polygonPreview_->setPath(path);
    }
}

void AnnotationCanvas::clearPendingCreation()
{
    pendingPoints_.clear();
    if (rectanglePreview_) {
        scene_->removeItem(rectanglePreview_);
        delete rectanglePreview_;
        rectanglePreview_ = nullptr;
    }
    if (rectangleBadgeBg_) {
        scene_->removeItem(rectangleBadgeBg_);
        delete rectangleBadgeBg_;
        rectangleBadgeBg_ = nullptr;
    }
    if (rectangleBadgeText_) {
        scene_->removeItem(rectangleBadgeText_);
        delete rectangleBadgeText_;
        rectangleBadgeText_ = nullptr;
    }
    if (polygonPreview_) {
        scene_->removeItem(polygonPreview_);
        delete polygonPreview_;
        polygonPreview_ = nullptr;
    }
}

void AnnotationCanvas::finishPolygon()
{
    if (pendingPoints_.size() < 2) {
        clearPendingCreation();
        return;
    }
    if (!model_ || activeLabel_ <= 0) {
        emit statusMessage(QStringLiteral("Select a label before drawing"));
        clearPendingCreation();
        return;
    }
    const bool polygon = tool_ == CanvasTool::Polygon;
    if (polygon && pendingPoints_.size() < 3) {
        emit statusMessage(QStringLiteral("A polygon needs at least three points"));
        clearPendingCreation();
        return;
    }
    cvat::Shape shape;
    shape.labelId = activeLabel_;
    shape.type = polygon ? QStringLiteral("polygon") : QStringLiteral("polyline");
    shape.frame = model_->currentFrame();
    for (const auto& point : pendingPoints_) {
        shape.points.push_back(point.x());
        shape.points.push_back(point.y());
    }
    clearPendingCreation();
    model_->addShape(shape);
    emit shapeCreated(model_->selection().isEmpty() ? QString() : *model_->selection().begin());
}

void AnnotationCanvas::beginMoveOrResize(AnnotationItem* item, const QPointF& scenePosition,
                                          bool additive)
{
    const QString key = item->key();
    if (additive) {
        model_->toggleSelection(key);
        if (!model_->selection().contains(key)) {
            return;
        }
    } else {
        model_->selectOnly(key);
    }
    updateSelectionVisuals();

    dragItem_ = item;
    dragShape_ = item->annotationShape();
    dragOriginal_ = dragShape_;
    dragStart_ = scenePosition;
    dragHandle_ = item->handleAt(item->mapFromScene(scenePosition),
                                 10.0 / std::max(0.05, zoom()));
    if (dragHandle_ == 8) {
        interaction_ = Interaction::Rotate;
        setCursor(Qt::CrossCursor);
    } else {
        interaction_ = dragHandle_ >= 0 ? Interaction::Resize : Interaction::Move;
        setCursor(dragHandle_ >= 0 ? cursorForHandle(dragHandle_) : Qt::ClosedHandCursor);
    }
}

void AnnotationCanvas::applyMove(const QPointF& scenePosition)
{
    if (!dragItem_) {
        return;
    }
    const QPointF delta = scenePosition - dragStart_;
    dragShape_ = dragOriginal_;
    Geometry::translate(dragShape_.points, delta.x(), delta.y());
    dragItem_->setShape(dragShape_);
}

void AnnotationCanvas::applyResize(const QPointF& scenePosition)
{
    if (!dragItem_) {
        return;
    }
    dragShape_ = dragOriginal_;
    const QString type = dragShape_.type;
    if (type == QStringLiteral("rectangle") || type == QStringLiteral("ellipse") ||
        type == QStringLiteral("mask")) {
        if (dragShape_.points.size() < 4) {
            return;
        }
        QRectF rect = Geometry::rectangle(dragShape_.points).toRectF();
        const QPointF center = rect.center();
        const double angle = dragShape_.rotation;
        const bool rotated = !qFuzzyIsNull(angle);
        // Resize in the box's own unrotated frame so a rotated box keeps its
        // angle while a corner or edge follows the pointer.
        auto toLocal = [&](const QPointF& point) {
            if (!rotated) {
                return point;
            }
            const double radians = qDegreesToRadians(-angle);
            const double dx = point.x() - center.x();
            const double dy = point.y() - center.y();
            return QPointF(center.x() + dx * std::cos(radians) - dy * std::sin(radians),
                           center.y() + dx * std::sin(radians) + dy * std::cos(radians));
        };
        const QPointF handlePos = toLocal(scenePosition);
        switch (dragHandle_) {
        case 0: rect.setTopLeft(handlePos); break;
        case 1: rect.setTopRight(handlePos); break;
        case 2: rect.setBottomRight(handlePos); break;
        case 3: rect.setBottomLeft(handlePos); break;
        case 4: rect.setTop(handlePos.y()); break;
        case 5: rect.setRight(handlePos.x()); break;
        case 6: rect.setBottom(handlePos.y()); break;
        case 7: rect.setLeft(handlePos.x()); break;
        default: break;
        }
        rect = rect.normalized();
        if (rect.width() < 1.0 || rect.height() < 1.0) {
            return;
        }
        if (rotated) {
            // The stored points stay axis-aligned; move the box centre back to
            // where the resized local rect sits in the rotated frame.
            const QPointF localCenter = rect.center();
            const double radians = qDegreesToRadians(angle);
            const double dx = localCenter.x() - center.x();
            const double dy = localCenter.y() - center.y();
            const QPointF worldCenter(center.x() + dx * std::cos(radians) - dy * std::sin(radians),
                                      center.y() + dx * std::sin(radians) + dy * std::cos(radians));
            const double width = rect.width();
            const double height = rect.height();
            rect = QRectF(worldCenter.x() - width / 2.0, worldCenter.y() - height / 2.0,
                          width, height);
        }
        dragShape_.points = {rect.left(), rect.top(), rect.right(), rect.bottom()};
    } else {
        const int index = dragHandle_ * 2;
        if (index + 1 < dragShape_.points.size()) {
            dragShape_.points[index] = scenePosition.x();
            dragShape_.points[index + 1] = scenePosition.y();
        }
    }
    dragItem_->setShape(dragShape_);
}

void AnnotationCanvas::applyRotate(const QPointF& scenePosition, Qt::KeyboardModifiers modifiers)
{
    if (!dragItem_) {
        return;
    }
    const RectD rect = Geometry::rectangle(dragOriginal_.points);
    const QPointF center = rect.center();
    // The grip sits above the box, so a pointer straight up means 0 degrees.
    double degrees = qRadiansToDegrees(
        std::atan2(scenePosition.y() - center.y(), scenePosition.x() - center.x())) + 90.0;
    if (modifiers & Qt::ShiftModifier) {
        degrees = std::round(degrees / 15.0) * 15.0;
    }
    dragShape_ = dragOriginal_;
    dragShape_.rotation = normalizeRotation(degrees);
    dragItem_->setShape(dragShape_);
}

void AnnotationCanvas::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::MiddleButton || (spacePanning_ && event->button() == Qt::LeftButton)) {
        interactionBeforePan_ = interaction_;
        interaction_ = Interaction::Pan;
        panLast_ = event->position();
        setCursor(Qt::ClosedHandCursor);
        return;
    }

    const QPointF scenePosition = mapToScene(event->position().toPoint());

    if (event->button() == Qt::RightButton) {
        if (interaction_ == Interaction::PlaceTemplate) {
            cancelTemplatePlacement();
            return;
        }
        if (interaction_ == Interaction::SelectArea) {
            clearPendingCreation();
            interaction_ = Interaction::None;
            setCursor(areaSelectionEnabled_ ? Qt::CrossCursor : Qt::ArrowCursor);
            emit statusMessage(QStringLiteral("Area selection cancelled"));
            return;
        }
        if (interaction_ == Interaction::CreateRectangle || tool_ == CanvasTool::AutoAnnotate) {
            clearPendingCreation();
            interaction_ = Interaction::None;
            setTool(CanvasTool::Select);
            emit toolChanged(CanvasTool::Select);
            setCursor(Qt::ArrowCursor);
            emit statusMessage(QStringLiteral("Rectangle creation cancelled"));
            return;
        }
        if (!pendingPoints_.isEmpty()) {
            finishPolygon();
            return;
        }

        AnnotationItem* item = annotationAt(scenePosition);
        if (item) {
            if (model_ && !model_->selection().contains(item->key())) {
                model_->selectOnly(item->key());
            }
            emit annotationContextMenuRequested(item->key(), event->globalPosition().toPoint());
            event->accept();
            return;
        }
        return;
    }

    if (event->button() != Qt::LeftButton || !model_) {
        QGraphicsView::mousePressEvent(event);
        return;
    }

    if (interaction_ == Interaction::PlaceTemplate) {
        placeTemplateAt(scenePosition);
        return;
    }

    if (tool_ == CanvasTool::AutoAnnotate) {
        interaction_ = Interaction::CreateRectangle;
        creationStart_ = scenePosition;
        updateRectanglePreview(scenePosition, scenePosition);
        return;
    }

    if (areaSelectionEnabled_) {
        if (interaction_ == Interaction::SelectArea) {
            // A plain click (no drag) completes the area on the second click.
            finishAreaSelection(scenePosition);
            return;
        }
        interaction_ = Interaction::SelectArea;
        creationStart_ = scenePosition;
        areaDrag_ = false;
        areaSelectionAdditive_ = event->modifiers() & Qt::ControlModifier;
        updateRectanglePreview(scenePosition, scenePosition, true);
        emit statusMessage(QStringLiteral("Drag to select labels (Ctrl to add, Esc to cancel)"));
        return;
    }

    if (tool_ == CanvasTool::Select) {
        const bool additive = event->modifiers() & Qt::ControlModifier;
        int handle = -1;
        AnnotationItem* item = handleItemAt(scenePosition, &handle);
        if (!item) {
            item = annotationAt(scenePosition);
        }
        if (item) {
            beginMoveOrResize(item, scenePosition, additive);
        } else {
            if (!(event->modifiers() & Qt::ControlModifier)) {
                model_->clearSelection();
            }
            interactionBeforePan_ = Interaction::None; // background-click pan: no prior interaction to restore
            interaction_ = Interaction::Pan;
            panLast_ = event->position();
            setCursor(Qt::ClosedHandCursor);
        }
        return;
    }

    if (activeLabel_ <= 0) {
        emit statusMessage(QStringLiteral("Select a label before drawing"));
        return;
    }

    if (tool_ == CanvasTool::Rectangle) {
        if (interaction_ == Interaction::CreateRectangle) {
            const QPointF start = creationStart_;
            interaction_ = Interaction::None;
            clearPendingCreation();
            createRectangle(start, scenePosition);
            setTool(CanvasTool::Select);
            emit toolChanged(CanvasTool::Select);
            return;
        }
        interaction_ = Interaction::CreateRectangle;
        creationStart_ = scenePosition;
        updateRectanglePreview(scenePosition, scenePosition);
        emit statusMessage(QStringLiteral("Click opposite corner to complete rectangle (Esc to cancel)"));
        return;
    }

    if (tool_ == CanvasTool::Points) {
        cvat::Shape shape;
        shape.labelId = activeLabel_;
        shape.type = QStringLiteral("points");
        shape.points = {scenePosition.x(), scenePosition.y()};
        shape.frame = model_->currentFrame();
        shape.zOrder = model_->nextZOrder();
        model_->addShape(shape);
        emit shapeCreated(model_->selection().isEmpty() ? QString() : *model_->selection().begin());
        return;
    }

    // Polygon and polyline: collect vertices until double-click/Enter/right-click.
    pendingPoints_.push_back(scenePosition);
    updatePolygonPreview(scenePosition);
}

void AnnotationCanvas::mouseMoveEvent(QMouseEvent* event)
{
    lastCursor_ = event->position().toPoint();
    cursorInside_ = true;
    updateCrosshair();

    const QPointF scenePosition = mapToScene(event->position().toPoint());

    switch (interaction_) {
    case Interaction::Pan: {
        const QPointF delta = event->position() - panLast_;
        panLast_ = event->position();
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() -
                                        static_cast<int>(delta.x()));
        verticalScrollBar()->setValue(verticalScrollBar()->value() -
                                      static_cast<int>(delta.y()));
        return;
    }
    case Interaction::Move:
        applyMove(scenePosition);
        return;
    case Interaction::Resize:
        applyResize(scenePosition);
        return;
    case Interaction::Rotate:
        applyRotate(scenePosition, event->modifiers());
        return;
    case Interaction::CreateRectangle:
        updateRectanglePreview(creationStart_, scenePosition);
        return;
    case Interaction::SelectArea:
        if ((scenePosition - creationStart_).manhattanLength() >
            3.0 / std::max(0.05, zoom())) {
            areaDrag_ = true;
        }
        updateRectanglePreview(creationStart_, scenePosition, true);
        return;
    case Interaction::PlaceTemplate:
        updateTemplatePreview(scenePosition);
        return;
    case Interaction::None:
        break;
    }

    if (tool_ == CanvasTool::Polygon || tool_ == CanvasTool::Polyline) {
        if (!pendingPoints_.isEmpty()) {
            updatePolygonPreview(scenePosition);
        }
    }

    if (tool_ == CanvasTool::Select) {
        int handle = -1;
        if (handleItemAt(scenePosition, &handle)) {
            setCursor(handle == 8 ? Qt::CrossCursor : cursorForHandle(handle));
            return;
        }
        AnnotationItem* item = annotationAt(scenePosition);
        // Hover only changes the cursor. Selection is changed by clicks, so
        // moving the pointer never drops a multi-selection.
        if (!item) {
            setCursor(spacePanning_ ? Qt::OpenHandCursor : Qt::ArrowCursor);
            return;
        }
        setCursor(Qt::OpenHandCursor);
    }
}

void AnnotationCanvas::mouseReleaseEvent(QMouseEvent* event)
{
    if (interaction_ == Interaction::Pan) {
        if (event->button() == Qt::MiddleButton || event->button() == Qt::LeftButton) {
            // Restore the interaction that was active before panning started
            interaction_ = interactionBeforePan_;
            interactionBeforePan_ = Interaction::None;
            if (interaction_ == Interaction::PlaceTemplate || interaction_ == Interaction::CreateRectangle ||
                interaction_ == Interaction::SelectArea) {
                setCursor(Qt::CrossCursor);
            } else {
                setCursor(spacePanning_ ? Qt::OpenHandCursor
                                        : (tool_ == CanvasTool::Select ? Qt::ArrowCursor : Qt::CrossCursor));
            }
            return;
        }
    }

    if (interaction_ == Interaction::SelectArea) {
        if (event->button() != Qt::LeftButton) {
            return;
        }
        if (areaDrag_) {
            finishAreaSelection(mapToScene(event->position().toPoint()));
        } else if (AnnotationItem* item = annotationAt(creationStart_)) {
            clearPendingCreation();
            interaction_ = Interaction::None;
            if (areaSelectionAdditive_) {
                model_->toggleSelection(item->key());
            } else {
                model_->selectOnly(item->key());
            }
        }
        return;
    }

    if (interaction_ == Interaction::CreateRectangle && tool_ == CanvasTool::AutoAnnotate) {
        if (event->button() != Qt::LeftButton) {
            return;
        }
        const QPointF end = mapToScene(event->position().toPoint());
        const QRect region = QRectF(creationStart_, end).normalized()
                                 .intersected(QRectF(frame_.rect())).toAlignedRect();
        if (region.width() < 3 || region.height() < 3) {
            clearPendingCreation();
            interaction_ = Interaction::None;
            emit statusMessage(QStringLiteral("Drag a larger rectangle inside the image"));
            return;
        }
        setTool(CanvasTool::Select);
        emit toolChanged(CanvasTool::Select);
        emit detectionRegionDrawn(frame_.copy(region), region);
        return;
    }

    if (interaction_ == Interaction::CreateRectangle) {
        // Dragging is removed: mouse release NEVER creates a rectangle.
        // It strictly requires a second click.
        return;
    }

    if (interaction_ == Interaction::Move || interaction_ == Interaction::Resize ||
        interaction_ == Interaction::Rotate) {
        AnnotationItem* item = dragItem_;
        const bool changed = dragShape_.points != dragOriginal_.points ||
            dragShape_.rotation != dragOriginal_.rotation;
        interaction_ = Interaction::None;
        dragItem_ = nullptr;
        dragHandle_ = -1;
        setCursor(tool_ == CanvasTool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
        if (item && changed) {
            const QString key = item->key();
            model_->updateVisibleShape(key, dragShape_);
        }
        return;
    }

    QGraphicsView::mouseReleaseEvent(event);
}

void AnnotationCanvas::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (!pendingPoints_.isEmpty()) {
        finishPolygon();
        return;
    }
    if (event->button() == Qt::LeftButton && model_ && tool_ == CanvasTool::Select) {
        // Only focus when no other interaction owns the click. Template
        // placement and area selection still need the double-click press.
        if (interaction_ == Interaction::None) {
            const QPointF scenePosition = mapToScene(event->position().toPoint());
            if (AnnotationItem* item = annotationAt(scenePosition)) {
                model_->selectOnly(item->key());
                emit annotationActivated(item->key());
                event->accept();
                return;
            }
        }
        mousePressEvent(event);
        return;
    }
    QGraphicsView::mouseDoubleClickEvent(event);
}

void AnnotationCanvas::wheelEvent(QWheelEvent* event)
{
    // Scale by how far the wheel moved, so one notch is about 10% and trackpads
    // zoom smoothly. Horizontal scrolling does not zoom.
    const int delta = event->angleDelta().y();
    if (delta == 0) {
        event->ignore();
        return;
    }
    zoomAt(event->position().toPoint(), std::pow(1.1, delta / 120.0));
    event->accept();
}

void AnnotationCanvas::resizeEvent(QResizeEvent* event)
{
    QGraphicsView::resizeEvent(event);
    updateSceneRect();
    updateMiniMap();
}

void AnnotationCanvas::setMiniMapEnabled(bool enabled)
{
    miniMapEnabled_ = enabled;
    updateMiniMap();
}

void AnnotationCanvas::placeMiniMap()
{
    const int margin = 12;
    const QRect area = viewport()->geometry();
    miniMap_->move(area.right() - miniMap_->width() - margin,
                   area.bottom() - miniMap_->height() - margin);
}

void AnnotationCanvas::updateSceneRect()
{
    // Let the image move until its edge reaches the centre of the view. This is
    // only needed along an axis where the image is larger than the view; an
    // image that fits stays put, so fit-to-view does not gain scrollbars.
    const QRectF image = background_ ? background_->boundingRect() : QRectF();
    if (image.isEmpty()) {
        return;
    }
    // Compare against the whole widget, not the viewport: scrollbars shrink the
    // viewport, and using it would switch the margin on because of the scrollbars.
    const double s = std::max(1e-6, zoom());
    const QSizeF canvas = size();
    const double marginX = image.width() * s > canvas.width() ? canvas.width() / s / 2.0 : 0.0;
    const double marginY = image.height() * s > canvas.height() ? canvas.height() / s / 2.0 : 0.0;
    scene_->setSceneRect(image.adjusted(-marginX, -marginY, marginX, marginY));
}

void AnnotationCanvas::updateMiniMap()
{
    const QRectF frameRect = background_ ? background_->boundingRect() : QRectF();
    if (!miniMapEnabled_ || frame_.isNull() || frameRect.isEmpty()) {
        miniMap_->hide();
        return;
    }
    // Only useful when part of the frame is off screen.
    const QRectF visible = mapToScene(viewport()->rect()).boundingRect();
    const bool wholeFrameVisible = visible.contains(frameRect.adjusted(-0.5, -0.5, 0.5, 0.5));
    if (wholeFrameVisible) {
        miniMap_->hide();
        return;
    }
    miniMap_->setView(visible.intersected(frameRect), frameRect.size());
    placeMiniMap();
    miniMap_->show();
    miniMap_->raise();
}

void AnnotationCanvas::zoomAt(const QPoint& viewportPosition, double factor)
{
    const double current = zoom();
    const double next = Geometry::clamp(current * factor, 0.03, 40.0);
    if (std::abs(next - current) < 1e-9) {
        return;
    }

    // Keep the image point beneath the pointer stationary while changing the
    // view transform. This makes zooming useful on large technical drawings.
    const QPointF sceneBefore = mapToScene(viewportPosition);
    scale(next / current, next / current);
    const QPointF sceneAfter = mapToScene(viewportPosition);
    const QPointF correction = sceneAfter - sceneBefore;
    translate(correction.x(), correction.y());
    emit zoomChanged(zoom());
}

void AnnotationCanvas::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        spacePanning_ = true;
        setCursor(Qt::OpenHandCursor);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Escape) {
        if (interaction_ == Interaction::PlaceTemplate) {
            cancelTemplatePlacement();
            return;
        }
        clearPendingCreation();
        interaction_ = Interaction::None;
        setTool(CanvasTool::Select);
        emit toolChanged(CanvasTool::Select);
        setCursor(Qt::ArrowCursor);
        emit statusMessage(QStringLiteral("Ready"));
        return;
    }
    if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
        if (!pendingPoints_.isEmpty()) {
            finishPolygon();
            return;
        }
    }
    QGraphicsView::keyPressEvent(event);
}

void AnnotationCanvas::keyReleaseEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        spacePanning_ = false;
        if (interaction_ == Interaction::Pan) {
            // Restore the interaction active before Spacebar pan
            interaction_ = interactionBeforePan_;
            interactionBeforePan_ = Interaction::None;
        }
        if (interaction_ == Interaction::PlaceTemplate || interaction_ == Interaction::CreateRectangle ||
            interaction_ == Interaction::SelectArea) {
            setCursor(Qt::CrossCursor);
        } else {
            setCursor(tool_ == CanvasTool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
        }
        event->accept();
        return;
    }
    QGraphicsView::keyReleaseEvent(event);
}

void AnnotationCanvas::contextMenuEvent(QContextMenuEvent* event)
{
    const QPointF scenePosition = mapToScene(event->pos());
    AnnotationItem* item = annotationAt(scenePosition);
    if (item) {
        if (model_ && !model_->selection().contains(item->key())) {
            model_->selectOnly(item->key());
        }
        emit annotationContextMenuRequested(item->key(), event->globalPos());
        event->accept();
        return;
    }
    QGraphicsView::contextMenuEvent(event);
}

void AnnotationCanvas::fitToView()
{
    const QRectF rect = background_ ? background_->boundingRect() : scene_->sceneRect();
    if (!rect.isEmpty()) {
        fitInView(rect, Qt::KeepAspectRatio);
        emit zoomChanged(zoom());
    }
}

bool AnnotationCanvas::focusOnShape(const QString& key)
{
    if (!model_ || key.isEmpty()) {
        return false;
    }

    QRectF rect;
    if (AnnotationItem* item = itemForKey(key)) {
        rect = Geometry::shapeBounds(item->annotationShape()).toRectF();
    } else if (const auto visible = model_->visibleShape(key)) {
        rect = Geometry::shapeBounds(visible->shape).toRectF();
    }
    if (rect.isEmpty()) {
        return false;
    }

    // Keep a little context around the object instead of pressing it against
    // the viewport edges. Very small shapes get a minimum pixel margin.
    const double margin = std::max(8.0, std::max(rect.width(), rect.height()) * 0.25);
    rect.adjust(-margin, -margin, margin, margin);

    fitInView(rect, Qt::KeepAspectRatio);
    if (zoom() > 16.0) {
        // Avoid absurd magnification for a one-pixel shape.
        resetTransform();
        scale(16.0, 16.0);
        centerOn(rect.center());
    }
    emit zoomChanged(zoom());
    updateCrosshair();
    updateMiniMap();
    return true;
}

void AnnotationCanvas::zoomIn()
{
    zoomAt(viewport()->rect().center(), 1.2);
}

void AnnotationCanvas::zoomOut()
{
    zoomAt(viewport()->rect().center(), 1.0 / 1.2);
}

void AnnotationCanvas::resetZoom()
{
    resetTransform();
    emit zoomChanged(zoom());
}

double AnnotationCanvas::zoom() const
{
    return transform().m11();
}

void AnnotationCanvas::setCrosshairEnabled(bool enabled)
{
    crosshairEnabled_ = enabled;
    updateCrosshair();
}

void AnnotationCanvas::setGuideColor(const QColor& color)
{
    QPen pen(color);
    pen.setWidth(1);
    pen.setCosmetic(true);
    crosshairH_->setPen(pen);
    crosshairV_->setPen(pen);
}

void AnnotationCanvas::enterEvent(QEnterEvent* event)
{
    cursorInside_ = true;
    QGraphicsView::enterEvent(event);
}

void AnnotationCanvas::leaveEvent(QEvent* event)
{
    cursorInside_ = false;
    updateCrosshair();
    QGraphicsView::leaveEvent(event);
}

void AnnotationCanvas::updateCrosshair()
{
    // Guides only help while placing geometry, so hide them in Select mode.
    const bool drawing = tool_ != CanvasTool::Select || interaction_ == Interaction::PlaceTemplate;
    const bool visible = crosshairEnabled_ && cursorInside_ && drawing;
    crosshairH_->setVisible(visible);
    crosshairV_->setVisible(visible);
    if (!visible) {
        return;
    }

    // Span the visible part of the scene so the guides reach the window edges
    // at any zoom or scroll position.
    const QPointF cursor = mapToScene(lastCursor_);
    const QRectF area = mapToScene(viewport()->rect()).boundingRect();
    crosshairH_->setLine(area.left(), cursor.y(), area.right(), cursor.y());
    crosshairV_->setLine(cursor.x(), area.top(), cursor.x(), area.bottom());
}

} // namespace cvat
