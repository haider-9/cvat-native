#include "cvatnative/model/Annotation.h"
#include "cvatnative/annotation/AnnotationModel.h"
#include "cvatnative/api/Models.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointF>
#include <QSet>

#include <gtest/gtest.h>

#include <cmath>
#include <utility>

using namespace cvat;

namespace {
QJsonObject sampleData()
{
    return QJsonDocument::fromJson(R"({
        "version": 0,
        "tags": [
            {"id": 9, "frame": 0, "label_id": 2, "group": 0, "source": "manual",
             "attributes": [{"spec_id": 5, "value": "sunny"}]}
        ],
        "shapes": [
            {"id": 1, "type": "rectangle", "frame": 0, "label_id": 1,
             "points": [10, 20, 110, 220], "occluded": false, "outside": false,
             "z_order": 0, "rotation": 0, "group": 0, "source": "manual",
             "score": 1, "attributes": []},
            {"id": 2, "type": "polygon", "frame": 1, "label_id": 1,
             "points": [0, 0, 100, 0, 100, 100], "occluded": true, "outside": false,
             "z_order": 1, "rotation": 0, "group": 0, "source": "manual",
             "score": 1, "attributes": []}
        ],
        "tracks": [
            {"id": 3, "frame": 0, "label_id": 1, "group": 0, "source": "manual",
             "attributes": [],
             "shapes": [
                {"id": 30, "type": "rectangle", "frame": 0, "points": [0, 0, 10, 10],
                 "occluded": false, "outside": false, "z_order": 0, "rotation": 0,
                 "attributes": []},
                {"id": 31, "type": "rectangle", "frame": 10, "points": [100, 100, 110, 110],
                 "occluded": false, "outside": false, "z_order": 0, "rotation": 0,
                 "attributes": []}
             ]}
        ],
        "intervals": []
    })").object();
}
} // namespace

TEST(Label, FlattenHierarchy)
{
    const QJsonObject json = QJsonDocument::fromJson(R"({
        "id": 1,
        "name": "vehicle",
        "sublabels": [{
            "id": 2,
            "name": "car",
            "sublabels": [{"id": 3, "name": "sedan"}]
        }]
    })").object();
    const QVector<Label> flattened = flattenLabelHierarchy({Label::fromJson(json)});

    ASSERT_EQ(flattened.size(), 3);
    EXPECT_EQ(flattened[0].id, 1);
    EXPECT_EQ(flattened[1].id, 2);
    EXPECT_EQ(flattened[2].id, 3);
    for (const auto& label : flattened) {
        EXPECT_TRUE(label.sublabels.isEmpty());
    }
}

TEST(Annotation, ParsesLabeledData)
{
    const LabeledData data = LabeledData::fromJson(sampleData());
    ASSERT_EQ(data.shapes.size(), 2u);
    ASSERT_EQ(data.tracks.size(), 1u);
    ASSERT_EQ(data.tags.size(), 1u);
    EXPECT_EQ(data.shapes[0].labelId, 1);
    EXPECT_EQ(data.shapes[0].points.size(), 4u);
    EXPECT_TRUE(data.shapes[1].occluded);
    EXPECT_EQ(data.tracks[0].shapes.size(), 2u);
    EXPECT_EQ(data.tags[0].attributes[0].value, QStringLiteral("sunny"));
    EXPECT_EQ(data.shapeCount(), 5);
}

TEST(Annotation, SerializationRoundTrip)
{
    const LabeledData original = LabeledData::fromJson(sampleData());
    const LabeledData copy = LabeledData::fromJson(original.toJson());
    ASSERT_EQ(copy.shapes.size(), original.shapes.size());
    ASSERT_EQ(copy.tracks.size(), original.tracks.size());
    ASSERT_EQ(copy.tags.size(), original.tags.size());
    EXPECT_TRUE(copy.shapes[0] == original.shapes[0]);
    EXPECT_TRUE(copy.shapes[1] == original.shapes[1]);
    EXPECT_TRUE(copy.tracks[0] == original.tracks[0]);
    EXPECT_TRUE(copy.tags[0] == original.tags[0]);
    EXPECT_EQ(copy.toJson(), original.toJson());
}

TEST(Annotation, RotatedRectanglesSerializeWithUnrotatedCorners)
{
    LabeledData data = LabeledData::fromJson(sampleData());
    Shape& rectangle = data.shapes[0];
    TrackedShape& keyframe = data.tracks[0].shapes[0];
    rectangle.rotation = -15.5;
    keyframe.rotation = -30.0;

    const QJsonObject payload = data.toJson();
    const QJsonObject shapeJson = payload.value(QStringLiteral("shapes")).toArray()[0].toObject();
    const QJsonObject trackJson = payload.value(QStringLiteral("tracks")).toArray()[0].toObject();
    const QJsonObject keyframeJson = trackJson.value(QStringLiteral("shapes")).toArray()[0].toObject();
    EXPECT_DOUBLE_EQ(shapeJson.value(QStringLiteral("rotation")).toDouble(), 344.5);
    EXPECT_DOUBLE_EQ(keyframeJson.value(QStringLiteral("rotation")).toDouble(), 330.0);

    const LabeledData saved = LabeledData::fromJson(payload);
    EXPECT_EQ(saved.shapes[0].points, rectangle.points);
    EXPECT_EQ(saved.tracks[0].shapes[0].points, keyframe.points);

    QJsonObject legacy = rectangle.toJson();
    legacy.insert(QStringLiteral("rotation"), -15.5);
    EXPECT_DOUBLE_EQ(Shape::fromJson(legacy).rotation, 344.5);
}

TEST(Annotation, RotationNormalizationDropsNegativeAngles)
{
    EXPECT_DOUBLE_EQ(normalizeRotation(-15.5), 344.5);
    EXPECT_DOUBLE_EQ(normalizeRotation(-360.0), 0.0);
    EXPECT_DOUBLE_EQ(normalizeRotation(360.0), 0.0);
    EXPECT_DOUBLE_EQ(normalizeRotation(720.5), 0.5);
    EXPECT_FALSE(std::signbit(normalizeRotation(-0.0)));
}

TEST(Annotation, RectangleTrackInterpolatesAcrossZero)
{
    Track track = LabeledData::fromJson(sampleData()).tracks[0];
    track.shapes[0].rotation = 350.0;
    track.shapes[1].rotation = 10.0;

    const auto midpoint = track.interpolatedAt(5);
    ASSERT_TRUE(midpoint.has_value());
    EXPECT_DOUBLE_EQ(midpoint->rotation, 0.0);

    std::swap(track.shapes[0].rotation, track.shapes[1].rotation);
    const auto earlier = track.interpolatedAt(2);
    ASSERT_TRUE(earlier.has_value());
    EXPECT_DOUBLE_EQ(earlier->rotation, 6.0);
}

TEST(Annotation, TrackInterpolates)
{
    const LabeledData data = LabeledData::fromJson(sampleData());
    const Track& track = data.tracks[0];

    const auto atFive = track.interpolatedAt(5);
    ASSERT_TRUE(atFive.has_value());
    EXPECT_EQ(atFive->frame, 5);
    EXPECT_FALSE(atFive->id.has_value());
    EXPECT_DOUBLE_EQ(atFive->points[0], 50.0);
    EXPECT_DOUBLE_EQ(atFive->points[1], 50.0);
    EXPECT_DOUBLE_EQ(atFive->points[2], 60.0);

    const auto exact = track.interpolatedAt(10);
    ASSERT_TRUE(exact.has_value());
    EXPECT_TRUE(exact->id.has_value());
    EXPECT_EQ(*exact->id, 31);

    EXPECT_FALSE(track.interpolatedAt(-1).has_value());
}

TEST(Annotation, ShapeTypes)
{
    EXPECT_EQ(shapeTypeOrDefault(QStringLiteral("polygon")), QStringLiteral("polygon"));
    EXPECT_EQ(shapeTypeOrDefault(QStringLiteral("bogus")), QStringLiteral("rectangle"));
    EXPECT_TRUE(shapeTypeIsClosed(QStringLiteral("polygon")));
    EXPECT_FALSE(shapeTypeIsClosed(QStringLiteral("polyline")));
}

TEST(AnnotationModel, AddingAndUpdatingShapesIncrementsRevisionAndDirty)
{
    AnnotationModel model;
    EXPECT_FALSE(model.isDirty());
    const quint64 initialRevision = model.revision();

    Shape shape;
    shape.labelId = 1;
    shape.type = QStringLiteral("rectangle");
    shape.points = {10, 20, 100, 200};
    shape.frame = 0;
    model.addShape(shape);

    EXPECT_TRUE(model.isDirty());
    EXPECT_GT(model.revision(), initialRevision);

    const auto visible = model.visibleShapes();
    ASSERT_EQ(visible.size(), 1);
    const QString key = visible[0].key;

    const quint64 revAfterAdd = model.revision();
    Shape modified = visible[0].shape;
    modified.points = {15, 25, 105, 205};
    EXPECT_TRUE(model.updateVisibleShape(key, modified));

    EXPECT_TRUE(model.isDirty());
    EXPECT_GT(model.revision(), revAfterAdd);
}

TEST(AnnotationModel, RemovesIdenticalOverlappingShapesAsOneUndoStep)
{
    AnnotationModel model;
    Shape original;
    original.labelId = 1;
    original.points = {10, 20, 40, 50};

    Shape duplicate = original;
    duplicate.points = {40, 50, 10, 20};
    duplicate.source = QStringLiteral("auto");
    Shape elsewhere = original;
    elsewhere.points = {15, 20, 45, 50};
    Shape differentClass = original;
    differentClass.labelId = 2;
    Shape differentAttributes = original;
    differentAttributes.attributes = {{3, QStringLiteral("different")}};

    model.addShapes({original, duplicate, duplicate, elsewhere, differentClass, differentAttributes});
    model.setCurrentFrame(1);
    model.addShape(original);
    model.setCurrentFrame(0);
    EXPECT_EQ(model.removeDuplicateShapesOnCurrentFrame(), 2);
    ASSERT_EQ(model.visibleShapes().size(), 4);
    EXPECT_EQ(model.visibleShapes().first().shape.points, original.points);
    EXPECT_EQ(model.removeDuplicateShapesOnCurrentFrame(), 0);
    model.setCurrentFrame(1);
    EXPECT_EQ(model.visibleShapes().size(), 1);
    model.setCurrentFrame(0);
    EXPECT_TRUE(model.undo());
    EXPECT_EQ(model.visibleShapes().size(), 6);
}

TEST(AnnotationModel, HiddenLabelsAreExcludedFromVisibleDataAndSelection)
{
    AnnotationModel model;
    model.load(LabeledData::fromJson(sampleData()), 0);
    ASSERT_EQ(model.visibleShapes().size(), 2);
    ASSERT_EQ(model.visibleTags().size(), 1);

    const QString key = model.visibleShapes().first().key;
    model.selectOnly(key);
    ASSERT_TRUE(model.selection().contains(key));

    model.setLabelsHidden({1, 2}, true);
    EXPECT_TRUE(model.isLabelHidden(1));
    EXPECT_TRUE(model.isLabelHidden(2));
    EXPECT_TRUE(model.visibleShapes().isEmpty());
    EXPECT_TRUE(model.visibleTags().isEmpty());
    EXPECT_FALSE(model.visibleShape(key).has_value());
    EXPECT_TRUE(model.selection().isEmpty());

    model.setLabelsHidden({2}, false);
    EXPECT_TRUE(model.visibleShapes().isEmpty());
    EXPECT_EQ(model.visibleTags().size(), 1);

    model.showAllLabels();
    EXPECT_TRUE(model.hiddenLabels().isEmpty());
    EXPECT_EQ(model.visibleShapes().size(), 2);
    EXPECT_EQ(model.visibleTags().size(), 1);
}

TEST(AnnotationModel, BatchUpdatingShapesAndUndo)
{
    AnnotationModel model;
    Shape s1;
    s1.labelId = 1;
    s1.type = QStringLiteral("rectangle");
    s1.points = {10, 10, 50, 50};
    s1.frame = 0;
    model.addShape(s1);

    Shape s2;
    s2.labelId = 1;
    s2.type = QStringLiteral("rectangle");
    s2.points = {100, 100, 200, 200};
    s2.frame = 0;
    model.addShape(s2);

    const auto visible = model.visibleShapes();
    ASSERT_EQ(visible.size(), 2);

    Shape m1 = visible[0].shape;
    m1.points = {5, 5, 55, 55};
    Shape m2 = visible[1].shape;
    m2.points = {95, 95, 205, 205};

    const int updated = model.updateVisibleShapes({{visible[0].key, m1}, {visible[1].key, m2}});
    EXPECT_EQ(updated, 2);

    const auto visibleAfter = model.visibleShapes();
    ASSERT_EQ(visibleAfter.size(), 2);
    EXPECT_DOUBLE_EQ(visibleAfter[0].shape.points[0], 5.0);
    EXPECT_DOUBLE_EQ(visibleAfter[1].shape.points[0], 95.0);

    // Single undo reverts both shapes
    EXPECT_TRUE(model.canUndo());
    EXPECT_TRUE(model.undo());

    const auto visibleReverted = model.visibleShapes();
    ASSERT_EQ(visibleReverted.size(), 2);
    EXPECT_DOUBLE_EQ(visibleReverted[0].shape.points[0], 10.0);
    EXPECT_DOUBLE_EQ(visibleReverted[1].shape.points[0], 100.0);
}

TEST(AnnotationModel, BatchRelabelChangesOnlyClassAndUndoesAsOneStep)
{
    AnnotationModel model;

    Shape first;
    first.labelId = 1;
    first.type = QStringLiteral("rectangle");
    first.points = {10, 10, 50, 50};
    first.occluded = true;
    first.rotation = 15.0;
    first.attributes.push_back({7, QStringLiteral("yes")});

    Shape second;
    second.labelId = 2;
    second.type = QStringLiteral("rectangle");
    second.points = {100, 100, 200, 200};
    second.attributes.push_back({9, QStringLiteral("no")});

    model.addShapes({first, second});
    const auto before = model.visibleShapes();
    ASSERT_EQ(before.size(), 2);

    QSet<QString> keys;
    keys.insert(before[0].key);
    keys.insert(before[1].key);

    EXPECT_EQ(model.setObjectLabels(keys, 7), 2);

    const auto after = model.visibleShapes();
    ASSERT_EQ(after.size(), 2);
    EXPECT_EQ(after[0].shape.labelId, 7);
    EXPECT_EQ(after[1].shape.labelId, 7);
    EXPECT_EQ(after[0].shape.points, before[0].shape.points);
    EXPECT_EQ(after[1].shape.points, before[1].shape.points);
    EXPECT_EQ(after[0].shape.attributes, before[0].shape.attributes);
    EXPECT_EQ(after[1].shape.attributes, before[1].shape.attributes);
    EXPECT_TRUE(after[0].shape.occluded);
    EXPECT_DOUBLE_EQ(after[0].shape.rotation, 15.0);

    ASSERT_TRUE(model.canUndo());
    ASSERT_TRUE(model.undo());
    const auto reverted = model.visibleShapes();
    ASSERT_EQ(reverted.size(), 2);
    EXPECT_EQ(reverted[0].shape.labelId, 1);
    EXPECT_EQ(reverted[1].shape.labelId, 2);
}

TEST(AnnotationModel, EveryMutationUndoesOnlyTheTouchedObject)
{
    AnnotationModel model;
    model.load(LabeledData::fromJson(sampleData()), 0);
    const Shape original = model.data().shapes[0];
    const QString key = model.keyForShape(original);
    ASSERT_TRUE(model.visibleShape(key).has_value());

    Shape moved = original;
    moved.points = {11, 21, 111, 221};
    ASSERT_TRUE(model.updateVisibleShape(key, moved));
    ASSERT_TRUE(model.undo());
    EXPECT_EQ(model.visibleShape(key)->shape.points, original.points);
    ASSERT_TRUE(model.redo());

    const QVector<AttributeValue> attributes{{5, QStringLiteral("rain")}};
    ASSERT_TRUE(model.setObjectAttributes(key, attributes));
    ASSERT_TRUE(model.undo());
    EXPECT_EQ(model.visibleShape(key)->shape.attributes, original.attributes);

    ASSERT_TRUE(model.setObjectOccluded(key, true));
    ASSERT_TRUE(model.undo());
    EXPECT_EQ(model.visibleShape(key)->shape.occluded, original.occluded);

    ASSERT_TRUE(model.removeObject(key));
    EXPECT_FALSE(model.visibleShape(key).has_value());
    ASSERT_TRUE(model.undo());
    ASSERT_TRUE(model.visibleShape(key).has_value());

    Shape created;
    created.labelId = 1;
    created.type = QStringLiteral("rectangle");
    created.points = {40, 40, 60, 60};
    model.addShape(created);
    const auto visibleAfterAdd = model.visibleShapes();
    ASSERT_EQ(visibleAfterAdd.size(), 3);
    ASSERT_TRUE(model.undo());
    EXPECT_EQ(model.visibleShapes().size(), 2);
}

TEST(AnnotationModel, TrackUpdatesUndoAsOneStep)
{
    AnnotationModel model;
    model.load(LabeledData::fromJson(sampleData()), 0);
    const QString key = model.keyForTrack(model.data().tracks[0]);
    const auto before = model.visibleShape(key);
    ASSERT_TRUE(before.has_value());

    Shape moved = before->shape;
    moved.points = {5, 5, 15, 15};
    ASSERT_TRUE(model.updateVisibleShape(key, moved));
    ASSERT_TRUE(model.undo());
    ASSERT_TRUE(model.visibleShape(key).has_value());
    EXPECT_EQ(model.visibleShape(key)->shape.points, before->shape.points);
}

TEST(AnnotationModel, AddTagCreatesFrameTagAndUndo)
{
    AnnotationModel model;
    model.setCurrentFrame(4);

    Tag tag;
    tag.labelId = 3;
    model.addTag(tag);

    const auto tags = model.visibleTags();
    ASSERT_EQ(tags.size(), 1);
    EXPECT_EQ(tags[0].labelId, 3);
    EXPECT_EQ(tags[0].frame, 4);
    EXPECT_TRUE(tags[0].id.has_value());

    ASSERT_TRUE(model.canUndo());
    ASSERT_TRUE(model.undo());
    EXPECT_TRUE(model.visibleTags().isEmpty());
}

TEST(AnnotationModel, RecoveredDraftKeepsLocalIdsUnique)
{
    const QJsonObject draft = QJsonDocument::fromJson(R"({
        "version": 0,
        "tags": [],
        "tracks": [],
        "intervals": [],
        "shapes": [
            {"id": -1, "type": "rectangle", "frame": 0, "label_id": 1,
             "points": [0, 0, 10, 10], "occluded": false, "outside": false,
             "z_order": 0, "rotation": 0, "group": 0, "source": "manual",
             "score": 1, "attributes": []},
            {"id": -1, "type": "rectangle", "frame": 0, "label_id": 2,
             "points": [20, 20, 30, 30], "occluded": false, "outside": false,
             "z_order": 1, "rotation": 0, "group": 0, "source": "manual",
             "score": 1, "attributes": []}
        ]
    })").object();

    AnnotationModel model;
    model.load(LabeledData::fromJson(draft), 0);

    const auto visible = model.visibleShapes();
    ASSERT_EQ(visible.size(), 2);
    EXPECT_NE(visible[0].key, visible[1].key);
    EXPECT_NE(visible[0].objectId, visible[1].objectId);

    Shape created;
    created.labelId = 3;
    created.type = QStringLiteral("rectangle");
    created.points = {40, 40, 50, 50};
    created.frame = 0;
    model.addShape(created);

    QSet<QString> keys;
    QSet<int> ids;
    for (const auto& item : model.visibleShapes()) {
        keys.insert(item.key);
        ids.insert(item.objectId);
    }
    EXPECT_EQ(keys.size(), 3);
    EXPECT_EQ(ids.size(), 3);
}

TEST(AnnotationModel, NewShapesDoNotReuseRecoveredDraftIds)
{
    const QJsonObject draft = QJsonDocument::fromJson(R"({
        "version": 0,
        "tags": [],
        "tracks": [],
        "intervals": [],
        "shapes": [
            {"id": -7, "type": "rectangle", "frame": 0, "label_id": 1,
             "points": [0, 0, 10, 10], "occluded": false, "outside": false,
             "z_order": 0, "rotation": 0, "group": 0, "source": "manual",
             "score": 1, "attributes": []}
        ]
    })").object();

    AnnotationModel model;
    model.load(LabeledData::fromJson(draft), 0);
    const QString draftKey = model.visibleShapes().first().key;

    for (int i = 0; i < 2; ++i) {
        Shape created;
        created.labelId = 2;
        created.type = QStringLiteral("rectangle");
        created.points = {10.0 * i, 10.0 * i, 20.0 * i + 20.0, 20.0 * i + 20.0};
        created.frame = 0;
        model.addShape(created);
    }

    QSet<QString> keys;
    QSet<int> ids;
    for (const auto& item : model.visibleShapes()) {
        keys.insert(item.key);
        ids.insert(item.objectId);
    }
    EXPECT_EQ(keys.size(), 3);
    EXPECT_EQ(ids.size(), 3);
    EXPECT_TRUE(keys.contains(draftKey));
}

TEST(AnnotationModel, HitCandidatesPreferSmallShapesOverBackgroundBoxes)
{
    const QJsonObject data = QJsonDocument::fromJson(R"({
        "version": 0,
        "tags": [],
        "tracks": [],
        "intervals": [],
        "shapes": [
            {"id": 11, "type": "rectangle", "frame": 0, "label_id": 1,
             "points": [0, 0, 1000, 1000], "occluded": false, "outside": false,
             "z_order": 0, "rotation": 0, "group": 0, "source": "manual",
             "score": 1, "attributes": []},
            {"id": 12, "type": "rectangle", "frame": 0, "label_id": 2,
             "points": [100, 100, 200, 200], "occluded": false, "outside": false,
             "z_order": 0, "rotation": 0, "group": 0, "source": "manual",
             "score": 1, "attributes": []},
            {"id": 13, "type": "rectangle", "frame": 0, "label_id": 3,
             "points": [100, 100, 200, 200], "occluded": false, "outside": false,
             "z_order": 4, "rotation": 0, "group": 0, "source": "manual",
             "score": 1, "attributes": []},
            {"id": 14, "type": "rectangle", "frame": 0, "label_id": 4,
             "points": [100, 100, 200, 200], "occluded": false, "outside": false,
             "z_order": 4, "rotation": 0, "group": 0, "source": "manual",
             "score": 1, "attributes": []}
        ]
    })").object();

    AnnotationModel model;
    model.load(LabeledData::fromJson(data), 0);

    // A click inside the small stack must not select the full-frame box.
    auto inside = model.hitCandidates(150, 150, 4.0);
    ASSERT_EQ(inside.size(), 4);
    EXPECT_EQ(inside[0], QStringLiteral("s:14"));
    EXPECT_EQ(inside[1], QStringLiteral("s:13"));
    EXPECT_EQ(inside[2], QStringLiteral("s:12"));
    EXPECT_EQ(inside[3], QStringLiteral("s:11"));

    // Outside the small objects the background box is the only candidate.
    auto outside = model.hitCandidates(900, 101, 4.0);
    ASSERT_EQ(outside.size(), 1);
    EXPECT_EQ(outside[0], QStringLiteral("s:11"));
}

TEST(AnnotationModel, BuildPatchReportsOnlyChangedObjects)
{
    AnnotationModel model;
    model.load(LabeledData::fromJson(sampleData()), 0);
    EXPECT_FALSE(model.buildPatch().any());

    const Shape original = model.data().shapes[0];
    Shape modified = original;
    modified.points = {1, 2, 3, 4};
    ASSERT_TRUE(model.updateVisibleShape(model.keyForShape(original), modified));

    auto patch = model.buildPatch();
    ASSERT_TRUE(patch.hasUpdate());
    ASSERT_FALSE(patch.hasCreate());
    ASSERT_FALSE(patch.hasRemove());
    ASSERT_EQ(patch.update.shapes.size(), 1);
    EXPECT_EQ(patch.update.shapes[0].id, original.id);
    EXPECT_EQ(patch.update.shapes[0].points, modified.points);

    model.markClean();
    ASSERT_TRUE(model.removeObject(model.keyForShape(original)));
    patch = model.buildPatch();
    ASSERT_TRUE(patch.hasRemove());
    ASSERT_FALSE(patch.hasUpdate());
    ASSERT_EQ(patch.remove.shapes.size(), 1);
    EXPECT_EQ(patch.remove.shapes[0].id, original.id);

    model.markClean();
    Shape created;
    created.labelId = 1;
    created.type = QStringLiteral("rectangle");
    created.points = {5, 6, 7, 8};
    created.frame = 0;
    model.addShape(created);
    patch = model.buildPatch();
    ASSERT_TRUE(patch.hasCreate());
    ASSERT_FALSE(patch.hasUpdate());
    ASSERT_FALSE(patch.hasRemove());
    ASSERT_EQ(patch.create.shapes.size(), 1);
    EXPECT_FALSE(patch.create.shapes[0].id.has_value());
}

TEST(AnnotationModel, BuildPatchHandlesTracksAndTags)
{
    AnnotationModel model;
    model.load(LabeledData::fromJson(sampleData()), 0);

    Tag tag;
    tag.labelId = 2;
    tag.frame = 0;
    model.addTag(tag);
    auto patch = model.buildPatch();
    ASSERT_TRUE(patch.hasCreate());
    ASSERT_EQ(patch.create.tags.size(), 1);
    EXPECT_FALSE(patch.create.tags[0].id.has_value());

    model.markClean();
    ASSERT_TRUE(model.removeObject(model.keyForTag(model.data().tags[0])));
    patch = model.buildPatch();
    ASSERT_TRUE(patch.hasRemove());
    ASSERT_EQ(patch.remove.tags.size(), 1);
}

TEST(Annotation, CopiedTemplateDimensionAndPlacement)
{
    Shape shape;
    shape.labelId = 3;
    shape.type = QStringLiteral("rectangle");
    shape.points = {100, 200, 300, 400};
    shape.frame = 1;

    const double x1 = std::min(shape.points[0], shape.points[2]);
    const double x2 = std::max(shape.points[0], shape.points[2]);
    const double y1 = std::min(shape.points[1], shape.points[3]);
    const double y2 = std::max(shape.points[1], shape.points[3]);
    const double w = x2 - x1;
    const double h = y2 - y1;
    EXPECT_DOUBLE_EQ(w, 200.0);
    EXPECT_DOUBLE_EQ(h, 200.0);

    const QPointF placePos(500.0, 500.0);
    Shape placed;
    placed.labelId = shape.labelId;
    placed.type = shape.type;
    placed.points = QVector<double>{placePos.x() - w / 2.0, placePos.y() - h / 2.0,
                                    placePos.x() + w / 2.0, placePos.y() + h / 2.0};
    EXPECT_DOUBLE_EQ(placed.points[0], 400.0);
    EXPECT_DOUBLE_EQ(placed.points[1], 400.0);
    EXPECT_DOUBLE_EQ(placed.points[2], 600.0);
    EXPECT_DOUBLE_EQ(placed.points[3], 600.0);
    EXPECT_DOUBLE_EQ(placed.points[2] - placed.points[0], 200.0);
    EXPECT_DOUBLE_EQ(placed.points[3] - placed.points[1], 200.0);
}
