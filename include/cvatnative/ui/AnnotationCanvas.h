#pragma once

#include "cvatnative/annotation/AnnotationModel.h"

#include <QGraphicsView>
#include <QImage>
#include <QList>
#include <QPointF>
#include <QSet>
#include <QString>
#include <QVector>

class QGraphicsItem;
class QGraphicsLineItem;
class QResizeEvent;
class QGraphicsPathItem;
class QGraphicsPixmapItem;
class QGraphicsRectItem;
class QGraphicsScene;
class QGraphicsSimpleTextItem;

namespace cvat {

class AnnotationItem;
class MiniMap;

enum class CanvasTool { Select, Rectangle, Polygon, Polyline, Points, AutoAnnotate };

struct CopiedTemplate {
    bool valid = false;
    int labelId = 0;
    QString labelName;
    QColor color;
    QString shapeType{QStringLiteral("rectangle")};
    double width = 0.0;
    double height = 0.0;
    QVector<double> relativePoints;
    QVector<AttributeValue> attributes;
    bool occluded = false;
    double rotation = 0.0;
    int zOrder = 0;
    // Centre of this shape relative to the group anchor when several shapes
    // are placed together. Zero for a single shape.
    QPointF offset;
};

// High-performance canvas: the frame is a QPixmap, annotations are lightweight
// custom items in image-pixel coordinates. No per-frame widget construction and
// no copies of the full annotation set are made while dragging.
class AnnotationCanvas : public QGraphicsView {
    Q_OBJECT
public:
    explicit AnnotationCanvas(QWidget* parent = nullptr);

    void setModel(AnnotationModel* model);
    void setFrameImage(const QImage& image);
    QRect frameBounds() const { return frame_.rect(); }
    QImage frameImage() const { return frame_; }
    void setSuggestionBoxes(const QVector<QRectF>& boxes);
    void setTool(CanvasTool tool);
    [[nodiscard]] CanvasTool tool() const { return tool_; }
    void setActiveLabel(int labelId);
    [[nodiscard]] int activeLabel() const { return activeLabel_; }

    void startTemplatePlacement(const CopiedTemplate& tmpl);
    // Places a group of shapes together: a preview of all of them follows the
    // pointer, and one click places every shape at the same offsets.
    void startGroupPlacement(const QVector<CopiedTemplate>& items);
    void cancelTemplatePlacement();
    [[nodiscard]] bool isPlacingTemplate() const;

    void refreshItems();
    void fitToView();
    // Centers and zooms so one annotation fills the viewport with a small
    // margin. Returns false when the key has no drawable shape on this frame.
    bool focusOnShape(const QString& key);
    void zoomIn();
    void zoomOut();
    void resetZoom();
    [[nodiscard]] double zoom() const;

    // Thin horizontal and vertical guides that follow the pointer across the
    // whole visible area, as in CVAT's web client. On by default.
    void setCrosshairEnabled(bool enabled);
    [[nodiscard]] bool crosshairEnabled() const { return crosshairEnabled_; }
    void setGuideColor(const QColor& color);

    void setMiniMapEnabled(bool enabled);
    [[nodiscard]] bool miniMapEnabled() const { return miniMapEnabled_; }

    // When area selection is on, dragging on the canvas draws a selection
    // rectangle instead of creating an annotation. Labels whose bounding boxes
    // are fully inside it get selected, like CVAT's region selection.
    void setAreaSelectionEnabled(bool enabled);
    [[nodiscard]] bool areaSelectionEnabled() const { return areaSelectionEnabled_; }

signals:
    void statusMessage(const QString& message);
    void zoomChanged(double factor);
    void shapeCreated(const QString& key);
    void detectionRegionDrawn(const QImage& crop, const QRect& region);
    void toolChanged(CanvasTool tool);
    void templatePlaced(const QString& key);
    // Emitted when an annotation is double-clicked on the canvas, so the
    // workspace can zoom to it through the same path as the object list.
    void annotationActivated(const QString& key);
    void annotationContextMenuRequested(const QString& key, const QPoint& globalPos);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    enum class Interaction { None, Move, Resize, Rotate, CreateRectangle, Pan, PlaceTemplate, SelectArea };

    void updateSelectionVisuals();
    void updateCrosshair();
    void updateMiniMap();
    void placeMiniMap();
    void updateSceneRect();
    // Shapes under the point, smallest first, so a small shape nested inside a
    // large one stays selectable. Equal areas favour the one drawn on top.
    [[nodiscard]] QVector<QString> hitCandidates(const QPointF& scenePosition) const;
    [[nodiscard]] AnnotationItem* itemForKey(const QString& key) const;
    void clearPendingCreation();
    void finishPolygon();
    void updatePolygonPreview(const QPointF& cursor);
    void createRectangle(const QPointF& start, const QPointF& end);
    void updateRectanglePreview(const QPointF& start, const QPointF& end, bool forSelection = false);
    void selectShapesInRect(const QRectF& rect, bool additive);
    [[nodiscard]] QSet<QString> shapesInsideRect(const QRectF& rect) const;
    void finishAreaSelection(const QPointF& end);
    void updateTemplatePreview(const QPointF& center);
    void clearTemplatePreview();
    void clearTemplatePlacement();
    void placeTemplateAt(const QPointF& pos);
    void beginMoveOrResize(AnnotationItem* item, const QPointF& scenePosition,
                           bool additive);
    void applyMove(const QPointF& scenePosition);
    void applyResize(const QPointF& scenePosition);
    void applyRotate(const QPointF& scenePosition, Qt::KeyboardModifiers modifiers);
    void zoomAt(const QPoint& viewportPosition, double factor);
    [[nodiscard]] AnnotationItem* annotationAt(const QPointF& scenePosition) const;
    // A handle (including the rotation grip) of an already selected item under
    // the point. The rotation grip sits outside the shape, so normal hit
    // testing cannot find it.
    [[nodiscard]] AnnotationItem* handleItemAt(const QPointF& scenePosition,
                                               int* handle = nullptr) const;
    [[nodiscard]] cvat::Shape shapeAtScenePoint(const QPointF& point) const;

    AnnotationModel* model_ = nullptr;
    QGraphicsScene* scene_ = nullptr;
    QVector<QGraphicsRectItem*> suggestionItems_;
    QGraphicsPixmapItem* background_ = nullptr;
    QList<AnnotationItem*> items_;
    QGraphicsRectItem* rectanglePreview_ = nullptr;
    QGraphicsRectItem* rectangleBadgeBg_ = nullptr;
    QGraphicsSimpleTextItem* rectangleBadgeText_ = nullptr;
    QGraphicsPathItem* polygonPreview_ = nullptr;
    QGraphicsLineItem* crosshairH_ = nullptr;
    QGraphicsLineItem* crosshairV_ = nullptr;
    QPoint lastCursor_;
    MiniMap* miniMap_ = nullptr;
    bool miniMapEnabled_ = true;
    bool crosshairEnabled_ = true;
    bool areaSelectionEnabled_ = false;
    bool areaSelectionAdditive_ = false;
    bool areaDrag_ = false;
    bool cursorInside_ = false;
    QVector<CopiedTemplate> templates_;
    QList<QGraphicsItem*> templatePreviewItems_;
    QGraphicsRectItem* templateBadgeBg_ = nullptr;
    QGraphicsSimpleTextItem* templateBadgeText_ = nullptr;
    QImage frame_;
    CanvasTool tool_ = CanvasTool::Select;
    Interaction interaction_ = Interaction::None;
    int activeLabel_ = 0;

    AnnotationItem* dragItem_ = nullptr;
    cvat::Shape dragShape_;
    cvat::Shape dragOriginal_;
    QPointF dragStart_;
    int dragHandle_ = -1;
    QPointF panLast_;
    QPointF creationStart_;
    QVector<QPointF> pendingPoints_;
    bool firstImage_ = true;
    bool adjusting_ = false;
    bool spacePanning_ = false;
    Interaction interactionBeforePan_ = Interaction::None;
};

} // namespace cvat
