#include "cvatnative/annotation/AnnotationModel.h"

#include "cvatnative/annotation/Geometry.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QHash>
#include <QSet>
#include <QUndoCommand>

#include <algorithm>
#include <utility>

namespace cvat {

namespace {

void assignLocalIds(Shape& shape, int& nextId)
{
    if (!shape.id.has_value()) {
        shape.id = nextId--;
    }
    for (auto& element : shape.elements) {
        assignLocalIds(element, nextId);
    }
}

void assignLocalIds(Track& track, int& nextId)
{
    if (!track.id.has_value()) {
        track.id = nextId--;
    }
    for (auto& shape : track.shapes) {
        if (!shape.id.has_value()) {
            shape.id = nextId--;
        }
    }
    for (auto& element : track.elements) {
        assignLocalIds(element, nextId);
    }
}

void assignLocalIds(Tag& tag, int& nextId)
{
    if (!tag.id.has_value()) {
        tag.id = nextId--;
    }
}

void noteLocalIds(const Shape& shape, int& minimum)
{
    if (shape.id.has_value() && *shape.id < 0) {
        minimum = std::min(minimum, *shape.id);
    }
    for (const auto& element : shape.elements) {
        noteLocalIds(element, minimum);
    }
}

void noteLocalIds(const Track& track, int& minimum)
{
    if (track.id.has_value() && *track.id < 0) {
        minimum = std::min(minimum, *track.id);
    }
    for (const auto& shape : track.shapes) {
        if (shape.id.has_value() && *shape.id < 0) {
            minimum = std::min(minimum, *shape.id);
        }
    }
    for (const auto& element : track.elements) {
        noteLocalIds(element, minimum);
    }
}

void noteLocalIds(const Tag& tag, int& minimum)
{
    if (tag.id.has_value() && *tag.id < 0) {
        minimum = std::min(minimum, *tag.id);
    }
}

void makeLocalIdsUnique(Shape& shape, int& nextId, QSet<int>& seen)
{
    if (shape.id.has_value() && *shape.id < 0) {
        if (seen.contains(*shape.id)) {
            shape.id = nextId--;
        } else {
            seen.insert(*shape.id);
        }
    }
    for (auto& element : shape.elements) {
        makeLocalIdsUnique(element, nextId, seen);
    }
}

void makeLocalIdsUnique(Track& track, int& nextId, QSet<int>& seenTracks,
                        QSet<int>& seenShapes)
{
    if (track.id.has_value() && *track.id < 0) {
        if (seenTracks.contains(*track.id)) {
            track.id = nextId--;
        } else {
            seenTracks.insert(*track.id);
        }
    }
    for (auto& shape : track.shapes) {
        if (shape.id.has_value() && *shape.id < 0) {
            if (seenShapes.contains(*shape.id)) {
                shape.id = nextId--;
            } else {
                seenShapes.insert(*shape.id);
            }
        }
    }
    for (auto& element : track.elements) {
        makeLocalIdsUnique(element, nextId, seenTracks, seenShapes);
    }
}

void makeLocalIdsUnique(Tag& tag, int& nextId, QSet<int>& seen)
{
    if (tag.id.has_value() && *tag.id < 0) {
        if (seen.contains(*tag.id)) {
            tag.id = nextId--;
        } else {
            seen.insert(*tag.id);
        }
    }
}

QJsonObject stripped(Shape shape)
{
    shape.id.reset();
    QJsonArray elements;
    for (auto element : shape.elements) {
        elements.push_back(stripped(element));
    }
    shape.elements.clear();
    QJsonObject json = shape.toJson();
    json.remove(QStringLiteral("id"));
    if (!elements.isEmpty()) {
        json.insert(QStringLiteral("elements"), elements);
    }
    return json;
}

QJsonObject stripped(TrackedShape shape)
{
    shape.id.reset();
    QJsonObject json = shape.toJson();
    json.remove(QStringLiteral("id"));
    return json;
}

QJsonObject stripped(Track track)
{
    track.id.reset();
    QJsonArray shapes;
    for (auto shape : track.shapes) {
        shapes.push_back(stripped(shape));
    }
    QJsonArray elements;
    for (auto element : track.elements) {
        elements.push_back(stripped(element));
    }
    track.shapes.clear();
    track.elements.clear();
    QJsonObject json = track.toJson();
    json.remove(QStringLiteral("id"));
    json.insert(QStringLiteral("shapes"), shapes);
    if (!elements.isEmpty()) {
        json.insert(QStringLiteral("elements"), elements);
    } else {
        json.remove(QStringLiteral("elements"));
    }
    return json;
}

QJsonObject stripped(Tag tag)
{
    tag.id.reset();
    return tag.toJson();
}

Shape shapeFromTracked(const TrackedShape& tracked)
{
    Shape shape;
    shape.id = tracked.id;
    shape.type = tracked.type;
    shape.points = tracked.points;
    shape.frame = tracked.frame;
    shape.occluded = tracked.occluded;
    shape.outside = tracked.outside;
    shape.zOrder = tracked.zOrder;
    shape.rotation = tracked.rotation;
    shape.attributes = tracked.attributes;
    return shape;
}

bool differs(const Shape& a, const Shape& b) { return !(a == b); }
bool differs(const Track& a, const Track& b) { return !(a == b); }
bool differs(const Tag& a, const Tag& b) { return !(a == b); }

template <typename T, typename IdForItem, typename KeyForId, typename AssignDelta>
void appendTouchedDeltas(const QVector<T>& before, const QVector<T>& after,
                         const QSet<int>& touchedIds, IdForItem idForItem,
                         KeyForId keyForId, AssignDelta assignDelta,
                         QVector<ShapeDelta>& deltas)
{
    if (touchedIds.isEmpty()) {
        return;
    }
    // Only the ids touched by the current edit are indexed. Walking the two
    // vectors is still linear, but it avoids building a key string and hash
    // entry for every object in the job on every mouse release.
    QHash<int, int> beforeIndexes;
    QHash<int, int> afterIndexes;
    for (int i = 0; i < before.size(); ++i) {
        const int id = idForItem(before[i]);
        if (touchedIds.contains(id)) {
            beforeIndexes.insert(id, i);
        }
    }
    for (int i = 0; i < after.size(); ++i) {
        const int id = idForItem(after[i]);
        if (touchedIds.contains(id)) {
            afterIndexes.insert(id, i);
        }
    }
    for (const int id : touchedIds) {
        const int beforeIndex = beforeIndexes.value(id, -1);
        const int afterIndex = afterIndexes.value(id, -1);
        std::optional<T> beforeValue;
        std::optional<T> afterValue;
        if (beforeIndex >= 0) beforeValue = before[beforeIndex];
        if (afterIndex >= 0) afterValue = after[afterIndex];
        if (beforeValue == afterValue) {
            continue;
        }
        ShapeDelta delta;
        delta.key = keyForId(id);
        delta.beforeIndex = beforeIndex;
        delta.afterIndex = afterIndex;
        assignDelta(delta, beforeValue, afterValue);
        deltas.push_back(std::move(delta));
    }
}

QVector<ShapeDelta> makeDeltas(const LabeledData& before, const LabeledData& after,
                               const QSet<QString>& touchedKeys)
{
    QSet<int> shapeIds;
    QSet<int> trackIds;
    QSet<int> tagIds;
    for (const QString& key : touchedKeys) {
        if (key.size() < 3) {
            continue;
        }
        const int id = key.mid(2).toInt();
        const QChar kind = key.at(0);
        if (kind == QLatin1Char('s')) {
            shapeIds.insert(id);
        } else if (kind == QLatin1Char('t')) {
            trackIds.insert(id);
        } else if (kind == QLatin1Char('g')) {
            tagIds.insert(id);
        }
    }

    QVector<ShapeDelta> deltas;
    appendTouchedDeltas(before.shapes, after.shapes, shapeIds,
                        [](const Shape& shape) { return shape.id.value_or(0); },
                        [](int id) { return QStringLiteral("s:%1").arg(id); },
                        [](ShapeDelta& delta, const std::optional<Shape>& oldValue,
                           const std::optional<Shape>& newValue) {
        delta.before = oldValue;
        delta.after = newValue;
    }, deltas);
    appendTouchedDeltas(before.tracks, after.tracks, trackIds,
                        [](const Track& track) { return track.id.value_or(0); },
                        [](int id) { return QStringLiteral("t:%1").arg(id); },
                        [](ShapeDelta& delta, const std::optional<Track>& oldValue,
                           const std::optional<Track>& newValue) {
        delta.beforeTrack = oldValue;
        delta.afterTrack = newValue;
    }, deltas);
    appendTouchedDeltas(before.tags, after.tags, tagIds,
                        [](const Tag& tag) { return tag.id.value_or(0); },
                        [](int id) { return QStringLiteral("g:%1").arg(id); },
                        [](ShapeDelta& delta, const std::optional<Tag>& oldValue,
                           const std::optional<Tag>& newValue) {
        delta.beforeTag = oldValue;
        delta.afterTag = newValue;
    }, deltas);
    return deltas;
}

} // namespace

class ShapeChangeCommand : public QUndoCommand {
public:
    ShapeChangeCommand(AnnotationModel* model, QVector<ShapeDelta> deltas)
        : model_(model), deltas_(std::move(deltas))
    {
    }

    void undo() override { model_->applyDeltas(deltas_, true); }
    void redo() override { model_->applyDeltas(deltas_, false); }

private:
    AnnotationModel* model_;
    QVector<ShapeDelta> deltas_;
};

AnnotationModel::AnnotationModel(QObject* parent) : QObject(parent)
{
    undoStack_.setUndoLimit(80);
    connect(&undoStack_, &QUndoStack::indexChanged, this,
            [this]() { emit undoStackChanged(); });
}

void AnnotationModel::setLabels(const QVector<Label>& labels)
{
    labels_ = labels;
    emit changed();
}

const Label* AnnotationModel::label(int id) const
{
    for (const auto& label : labels_) {
        if (label.id == id) {
            return &label;
        }
    }
    return nullptr;
}

void AnnotationModel::load(const LabeledData& data, int frame)
{
    data_ = data;
    for (auto& shape : data_.shapes) {
        assignLocalIds(shape, nextLocalId_);
    }
    for (auto& track : data_.tracks) {
        assignLocalIds(track, nextLocalId_);
    }
    for (auto& tag : data_.tags) {
        assignLocalIds(tag, nextLocalId_);
    }

    // A draft recovered from a previous session keeps the negative ids it was
    // saved with. Move the allocator below them so newly drawn shapes cannot
    // reuse an id, then repair any duplicates an older draft may already hold.
    // Reused ids made several annotations share one selection key, so clicking
    // one could select (and show the class of) a different annotation.
    int minimumLocalId = 0;
    for (const auto& shape : data_.shapes) {
        noteLocalIds(shape, minimumLocalId);
    }
    for (const auto& track : data_.tracks) {
        noteLocalIds(track, minimumLocalId);
    }
    for (const auto& tag : data_.tags) {
        noteLocalIds(tag, minimumLocalId);
    }
    if (minimumLocalId < 0) {
        nextLocalId_ = std::min(nextLocalId_, minimumLocalId - 1);
    }

    QSet<int> seenShapes;
    for (auto& shape : data_.shapes) {
        makeLocalIdsUnique(shape, nextLocalId_, seenShapes);
    }
    QSet<int> seenTracks;
    QSet<int> seenTrackShapes;
    for (auto& track : data_.tracks) {
        makeLocalIdsUnique(track, nextLocalId_, seenTracks, seenTrackShapes);
    }
    QSet<int> seenTags;
    for (auto& tag : data_.tags) {
        makeLocalIdsUnique(tag, nextLocalId_, seenTags);
    }

    synced_ = data_;
    ++revision_;
    undoStack_.clear();
    selection_.clear();
    currentFrame_ = std::max(0, frame);
    setDirty(false);
    emit changed();
    emit selectionChanged();
    emit frameChanged(currentFrame_);
    emit undoStackChanged();
}

void AnnotationModel::reset()
{
    data_ = {};
    synced_ = {};
    ++revision_;
    undoStack_.clear();
    selection_.clear();
    nextLocalId_ = -1;
    currentFrame_ = 0;
    setDirty(false);
    emit changed();
    emit selectionChanged();
    emit frameChanged(0);
    emit undoStackChanged();
}

void AnnotationModel::setCurrentFrame(int frame)
{
    frame = std::max(0, frame);
    if (frame == currentFrame_) {
        return;
    }
    currentFrame_ = frame;
    selection_.clear();
    emit frameChanged(frame);
    emit selectionChanged();
    emit changed();
}

void AnnotationModel::beginMutation()
{
    mutationBefore_ = data_;
    mutationKeys_.clear();
}

void AnnotationModel::touchMutation(const QString& key)
{
    mutationKeys_.insert(key);
}

void AnnotationModel::endMutation()
{
    QVector<ShapeDelta> deltas = makeDeltas(mutationBefore_, data_, mutationKeys_);
    mutationBefore_ = {};
    mutationKeys_.clear();
    if (deltas.isEmpty()) {
        return;
    }
    ++revision_;
    undoStack_.push(new ShapeChangeCommand(this, std::move(deltas)));
    setDirty(true);
    emit changed();
}

void AnnotationModel::applyDeltas(const QVector<ShapeDelta>& deltas, bool reverse)
{
    QVector<ShapeDelta> ordered = deltas;
    std::sort(ordered.begin(), ordered.end(), [reverse](const ShapeDelta& a,
                                                         const ShapeDelta& b) {
        const int aIndex = reverse ? a.beforeIndex : a.afterIndex;
        const int bIndex = reverse ? b.beforeIndex : b.afterIndex;
        return aIndex < bIndex;
    });

    bool changedValue = false;
    auto apply = [&changedValue](auto& items, const QString& key, const auto& desired,
                                 int index, auto keyForItem) {
        auto it = std::find_if(items.begin(), items.end(), [&](const auto& item) {
            return keyForItem(item) == key;
        });
        if (it != items.end() && desired.has_value() && *it == *desired) {
            return;
        }
        if (it != items.end()) {
            items.erase(it);
            changedValue = true;
        }
        if (desired.has_value()) {
            const int insertionIndex = std::clamp(index, 0, static_cast<int>(items.size()));
            items.insert(insertionIndex, *desired);
            changedValue = true;
        }
    };

    for (const auto& delta : ordered) {
        if (delta.key.startsWith(QStringLiteral("s:"))) {
            apply(data_.shapes, delta.key, reverse ? delta.before : delta.after,
                  reverse ? delta.beforeIndex : delta.afterIndex,
                  [](const Shape& shape) {
                return QStringLiteral("s:%1").arg(shape.id.value_or(0));
            });
        } else if (delta.key.startsWith(QStringLiteral("t:"))) {
            apply(data_.tracks, delta.key,
                  reverse ? delta.beforeTrack : delta.afterTrack,
                  reverse ? delta.beforeIndex : delta.afterIndex,
                  [](const Track& track) {
                return QStringLiteral("t:%1").arg(track.id.value_or(0));
            });
        } else if (delta.key.startsWith(QStringLiteral("g:"))) {
            apply(data_.tags, delta.key, reverse ? delta.beforeTag : delta.afterTag,
                  reverse ? delta.beforeIndex : delta.afterIndex,
                  [](const Tag& tag) {
                return QStringLiteral("g:%1").arg(tag.id.value_or(0));
            });
        }
    }
    if (!changedValue) {
        return;
    }
    ++revision_;
    selection_.clear();
    setDirty(true);
    emit changed();
    emit selectionChanged();
}

void AnnotationModel::setDirty(bool dirty)
{
    if (dirty_ == dirty) {
        return;
    }
    dirty_ = dirty;
    emit dirtyChanged(dirty_);
}

QString AnnotationModel::keyForShape(const Shape& shape) const
{
    return QStringLiteral("s:%1").arg(shape.id.value_or(0));
}

QString AnnotationModel::keyForTrack(const Track& track) const
{
    return QStringLiteral("t:%1").arg(track.id.value_or(0));
}

QString AnnotationModel::keyForTag(const Tag& tag) const
{
    return QStringLiteral("g:%1").arg(tag.id.value_or(0));
}

QVector<AnnotationModel::VisibleShape> AnnotationModel::visibleShapes() const
{
    QVector<VisibleShape> visible;
    for (const auto& shape : data_.shapes) {
        if (shape.frame != currentFrame_ || shape.outside || hiddenLabels_.contains(shape.labelId)) {
            continue;
        }
        VisibleShape item;
        item.key = keyForShape(shape);
        item.objectId = shape.id.value_or(0);
        item.fromTrack = false;
        item.shape = shape;
        visible.push_back(item);
    }
    for (const auto& track : data_.tracks) {
        if (hiddenLabels_.contains(track.labelId)) {
            continue;
        }
        const auto interpolated = track.interpolatedAt(currentFrame_);
        if (!interpolated || interpolated->outside) {
            continue;
        }
        VisibleShape item;
        item.key = keyForTrack(track);
        item.objectId = track.id.value_or(0);
        item.fromTrack = true;
        item.shape = shapeFromTracked(*interpolated);
        item.shape.labelId = track.labelId;
        item.shape.frame = currentFrame_;
        item.shape.group = track.group;
        visible.push_back(item);
    }
    std::sort(visible.begin(), visible.end(), [](const VisibleShape& a, const VisibleShape& b) {
        if (a.shape.zOrder != b.shape.zOrder) {
            return a.shape.zOrder < b.shape.zOrder;
        }
        return a.objectId < b.objectId;
    });
    return visible;
}

QVector<QString> AnnotationModel::hitCandidates(double x, double y, double tolerance) const
{
    struct Candidate {
        QString key;
        double area;
        int zOrder;
        int objectId;
    };
    QVector<Candidate> found;
    for (const auto& visible : visibleShapes()) {
        if (!Geometry::hitTest(visible.shape, x, y, tolerance)) {
            continue;
        }
        const RectD box = Geometry::shapeBounds(visible.shape);
        found.push_back({visible.key, box.width * box.height, visible.shape.zOrder,
                         visible.objectId});
    }
    std::stable_sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) {
        // Most specific shape first. A full-frame background rectangle would
        // otherwise sit on top of every small object and take all the clicks.
        if (a.area != b.area) {
            return a.area < b.area;
        }
        if (a.zOrder != b.zOrder) {
            return a.zOrder > b.zOrder;
        }
        return a.objectId > b.objectId;
    });
    QVector<QString> keys;
    keys.reserve(found.size());
    for (const auto& candidate : found) {
        keys.push_back(candidate.key);
    }
    return keys;
}

QVector<Tag> AnnotationModel::visibleTags() const
{
    QVector<Tag> tags;
    for (const auto& tag : data_.tags) {
        if (tag.frame == currentFrame_ && !hiddenLabels_.contains(tag.labelId)) {
            tags.push_back(tag);
        }
    }
    return tags;
}

std::optional<AnnotationModel::VisibleShape> AnnotationModel::visibleShape(
    const QString& key) const
{
    for (auto& shape : visibleShapes()) {
        if (shape.key == key) {
            return shape;
        }
    }
    return std::nullopt;
}

void AnnotationModel::setLabelsHidden(const QSet<int>& labelIds, bool hidden)
{
    bool changed = false;
    for (int id : labelIds) {
        if (hidden && !hiddenLabels_.contains(id)) {
            hiddenLabels_.insert(id);
            changed = true;
        } else if (!hidden && hiddenLabels_.remove(id)) {
            changed = true;
        }
    }
    if (!changed) {
        return;
    }

    // Deselecting hidden objects keeps editing commands from touching classes
    // the user cannot see, including on frames other than the current one.
    const int before = selection_.size();
    for (const auto& shape : data_.shapes) {
        if (hiddenLabels_.contains(shape.labelId)) {
            selection_.remove(keyForShape(shape));
        }
    }
    for (const auto& track : data_.tracks) {
        if (hiddenLabels_.contains(track.labelId)) {
            selection_.remove(keyForTrack(track));
        }
    }
    for (const auto& tag : data_.tags) {
        if (hiddenLabels_.contains(tag.labelId)) {
            selection_.remove(keyForTag(tag));
        }
    }
    if (selection_.size() != before) {
        emit selectionChanged();
    }
    emit visibilityChanged();
}

void AnnotationModel::showAllLabels()
{
    if (hiddenLabels_.isEmpty()) {
        return;
    }
    hiddenLabels_.clear();
    emit visibilityChanged();
}

bool AnnotationModel::isLabelHidden(int labelId) const
{
    return hiddenLabels_.contains(labelId);
}

int AnnotationModel::nextZOrder() const
{
    int maximum = 0;
    for (const auto& shape : data_.shapes) {
        maximum = std::max(maximum, shape.zOrder);
    }
    for (const auto& track : data_.tracks) {
        for (const auto& shape : track.shapes) {
            maximum = std::max(maximum, shape.zOrder);
        }
    }
    return maximum + 1;
}

void AnnotationModel::addShape(Shape shape)
{
    addShapes({std::move(shape)});
}

void AnnotationModel::addShapes(const QVector<Shape>& shapes)
{
    if (shapes.isEmpty()) {
        return;
    }
    beginMutation();
    QSet<QString> keys;
    for (Shape shape : shapes) {
        shape.id = nextLocalId_--;
        shape.frame = currentFrame_;
        shape.zOrder = nextZOrder();
        data_.shapes.push_back(shape);
        const QString key = keyForShape(shape);
        keys.insert(key);
        touchMutation(key);
    }
    selection_ = keys;
    endMutation();
    emit selectionChanged();
}

void AnnotationModel::addTag(Tag tag)
{
    beginMutation();
    tag.id = nextLocalId_--;
    tag.frame = currentFrame_;
    data_.tags.push_back(tag);
    touchMutation(keyForTag(tag));
    endMutation();
}

bool AnnotationModel::updateVisibleShape(const QString& key, const Shape& shape)
{
    return updateVisibleShapes({{key, shape}}) > 0;
}

int AnnotationModel::updateVisibleShapes(const QVector<QPair<QString, Shape>>& updates)
{
    if (updates.isEmpty()) {
        return 0;
    }
    beginMutation();
    int changed = 0;
    for (const auto& pair : updates) {
        const QString& key = pair.first;
        const Shape& shape = pair.second;
        if (!key.contains(QLatin1Char(':'))) {
            continue;
        }
        const QChar kind = key.at(0);
        const int id = key.mid(2).toInt();

        if (kind == QLatin1Char('s')) {
            Shape* target = shapeById(id);
            if (!target) {
                continue;
            }
            const std::optional<int> persistedId = target->id;
            *target = shape;
            target->id = persistedId;
            target->frame = currentFrame_;
            touchMutation(key);
            ++changed;
        } else if (kind == QLatin1Char('t')) {
            Track* track = trackById(id);
            if (!track) {
                continue;
            }
            TrackedShape replacement;
            replacement.type = shape.type;
            replacement.points = shape.points;
            replacement.frame = currentFrame_;
            replacement.occluded = shape.occluded;
            replacement.outside = shape.outside;
            replacement.zOrder = shape.zOrder;
            replacement.rotation = shape.rotation;
            replacement.attributes = shape.attributes;

            auto it = std::find_if(track->shapes.begin(), track->shapes.end(),
                                   [this](const TrackedShape& keyframe) {
                return keyframe.frame == currentFrame_;
            });
            if (it != track->shapes.end()) {
                replacement.id = it->id;
                *it = replacement;
            } else {
                track->shapes.push_back(replacement);
                std::sort(track->shapes.begin(), track->shapes.end(),
                          [](const TrackedShape& a, const TrackedShape& b) {
                    return a.frame < b.frame;
                });
            }
            touchMutation(key);
            ++changed;
        }
    }
    if (changed == 0) {
        mutationBefore_ = {};
        mutationKeys_.clear();
        return 0;
    }
    endMutation();
    return changed;
}

int AnnotationModel::removeDuplicateShapesOnCurrentFrame()
{
    QSet<QByteArray> seen;
    QSet<QString> duplicates;
    for (const auto& shape : data_.shapes) {
        if (shape.frame != currentFrame_ || shape.outside ||
            hiddenLabels_.contains(shape.labelId) || !shape.elements.isEmpty()) {
            continue;
        }

        QJsonObject signature = shape.toJson();
        signature.remove(QStringLiteral("id"));
        signature.remove(QStringLiteral("z_order"));
        signature.remove(QStringLiteral("source"));
        if (shape.type == QStringLiteral("rectangle") && shape.points.size() == 4) {
            const auto& p = shape.points;
            signature.insert(QStringLiteral("points"), QJsonArray{
                std::min(p[0], p[2]), std::min(p[1], p[3]),
                std::max(p[0], p[2]), std::max(p[1], p[3])});
        }
        const auto key = QJsonDocument(signature).toJson(QJsonDocument::Compact);
        if (seen.contains(key)) {
            duplicates.insert(keyForShape(shape));
        } else {
            seen.insert(key);
        }
    }

    return removeObjects(duplicates) ? int(duplicates.size()) : 0;
}

bool AnnotationModel::removeObject(const QString& key)
{
    return removeObjects({key});
}

bool AnnotationModel::removeObjects(const QSet<QString>& keys)
{
    if (keys.isEmpty()) {
        return false;
    }
    bool removed = false;
    beginMutation();
    for (const QString& key : keys) {
        if (key.size() < 3) {
            continue;
        }
        const QChar kind = key.at(0);
        const int id = key.mid(2).toInt();
        if (kind == QLatin1Char('s')) {
            const auto oldSize = data_.shapes.size();
            data_.shapes.erase(std::remove_if(data_.shapes.begin(), data_.shapes.end(),
                                              [id](const Shape& shape) {
                return shape.id.value_or(0) == id;
            }), data_.shapes.end());
            if (data_.shapes.size() != oldSize) {
                removed = true;
                touchMutation(key);
            }
        } else if (kind == QLatin1Char('t')) {
            const auto oldSize = data_.tracks.size();
            data_.tracks.erase(std::remove_if(data_.tracks.begin(), data_.tracks.end(),
                                              [id](const Track& track) {
                return track.id.value_or(0) == id;
            }), data_.tracks.end());
            if (data_.tracks.size() != oldSize) {
                removed = true;
                touchMutation(key);
            }
        } else if (kind == QLatin1Char('g')) {
            const auto oldSize = data_.tags.size();
            data_.tags.erase(std::remove_if(data_.tags.begin(), data_.tags.end(),
                                            [id](const Tag& tag) {
                return tag.id.value_or(0) == id;
            }), data_.tags.end());
            if (data_.tags.size() != oldSize) {
                removed = true;
                touchMutation(key);
            }
        }
    }
    if (!removed) {
        return false;
    }
    for (const auto& key : keys) {
        selection_.remove(key);
    }
    endMutation();
    emit selectionChanged();
    return true;
}

bool AnnotationModel::setObjectLabel(const QString& key, int labelId)
{
    if (key.size() < 3) {
        return false;
    }
    const QChar kind = key.at(0);
    const int id = key.mid(2).toInt();
    beginMutation();
    bool changedValue = false;
    if (kind == QLatin1Char('s')) {
        if (Shape* shape = shapeById(id)) {
            changedValue = shape->labelId != labelId;
            shape->labelId = labelId;
        }
    } else if (kind == QLatin1Char('t')) {
        if (Track* track = trackById(id)) {
            changedValue = track->labelId != labelId;
            track->labelId = labelId;
        }
    } else if (kind == QLatin1Char('g')) {
        if (Tag* tag = tagById(id)) {
            changedValue = tag->labelId != labelId;
            tag->labelId = labelId;
        }
    }
    if (!changedValue) {
        return false;
    }
    touchMutation(key);
    endMutation();
    return true;
}

int AnnotationModel::setObjectLabels(const QSet<QString>& keys, int labelId)
{
    if (keys.isEmpty()) {
        return 0;
    }

    beginMutation();
    int changed = 0;
    for (const QString& key : keys) {
        if (key.size() < 3) {
            continue;
        }
        const QChar kind = key.at(0);
        const int id = key.mid(2).toInt();
        if (kind == QLatin1Char('s')) {
            if (Shape* shape = shapeById(id); shape && shape->labelId != labelId) {
                shape->labelId = labelId;
                touchMutation(key);
                ++changed;
            }
        } else if (kind == QLatin1Char('t')) {
            if (Track* track = trackById(id); track && track->labelId != labelId) {
                track->labelId = labelId;
                touchMutation(key);
                ++changed;
            }
        } else if (kind == QLatin1Char('g')) {
            if (Tag* tag = tagById(id); tag && tag->labelId != labelId) {
                tag->labelId = labelId;
                touchMutation(key);
                ++changed;
            }
        }
    }
    endMutation();
    return changed;
}

bool AnnotationModel::setObjectAttributes(const QString& key,
                                          const QVector<AttributeValue>& attributes)
{
    if (key.size() < 3) {
        return false;
    }
    const QChar kind = key.at(0);
    const int id = key.mid(2).toInt();
    beginMutation();
    bool changedValue = false;
    if (kind == QLatin1Char('s')) {
        if (Shape* shape = shapeById(id)) {
            changedValue = shape->attributes != attributes;
            shape->attributes = attributes;
        }
    } else if (kind == QLatin1Char('t')) {
        if (Track* track = trackById(id)) {
            changedValue = track->attributes != attributes;
            track->attributes = attributes;
            for (auto& keyframe : track->shapes) {
                if (keyframe.frame == currentFrame_) {
                    keyframe.attributes = attributes;
                    break;
                }
            }
        }
    } else if (kind == QLatin1Char('g')) {
        if (Tag* tag = tagById(id)) {
            changedValue = tag->attributes != attributes;
            tag->attributes = attributes;
        }
    }
    if (!changedValue) {
        return false;
    }
    touchMutation(key);
    endMutation();
    return true;
}

bool AnnotationModel::setObjectOccluded(const QString& key, bool occluded)
{
    if (key.size() < 3) {
        return false;
    }
    const QChar kind = key.at(0);
    const int id = key.mid(2).toInt();
    beginMutation();
    bool changedValue = false;
    if (kind == QLatin1Char('s')) {
        if (Shape* shape = shapeById(id)) {
            changedValue = shape->occluded != occluded;
            shape->occluded = occluded;
        }
    } else if (kind == QLatin1Char('t')) {
        if (Track* track = trackById(id)) {
            for (auto& keyframe : track->shapes) {
                if (keyframe.frame == currentFrame_) {
                    changedValue = keyframe.occluded != occluded;
                    keyframe.occluded = occluded;
                    break;
                }
            }
        }
    }
    if (!changedValue) {
        return false;
    }
    touchMutation(key);
    endMutation();
    return true;
}

void AnnotationModel::markClean()
{
    synced_ = data_;
    setDirty(false);
}

bool AnnotationModel::hasChanges() const
{
    return data_.toJson() != synced_.toJson();
}

AnnotationModel::PatchSet AnnotationModel::buildPatch() const
{
    PatchSet patch;
    patch.create.version = data_.version;
    patch.update.version = data_.version;
    patch.remove.version = data_.version;

    auto appendShape = [&patch](LabeledData& target, const Shape& shape, bool create) {
        if (create) {
            target.shapes.push_back(Shape::fromJson(stripped(shape)));
        } else {
            target.shapes.push_back(shape);
        }
    };

    // Index the synced objects by id once. A linear search per object makes
    // building the patch O(n²), which freezes the UI for jobs with tens of
    // thousands of annotations.
    QHash<int, qsizetype> syncedShapes;
    for (qsizetype i = 0; i < synced_.shapes.size(); ++i) {
        const int id = synced_.shapes[i].id.value_or(-1);
        if (id >= 0 && !syncedShapes.contains(id)) {
            syncedShapes.insert(id, i);
        }
    }
    QSet<int> currentShapeIds;
    for (const auto& current : data_.shapes) {
        const int id = current.id.value_or(-1);
        if (id < 0) {
            appendShape(patch.create, current, true);
            continue;
        }
        currentShapeIds.insert(id);
        const auto found = syncedShapes.constFind(id);
        if (found == syncedShapes.constEnd()) {
            appendShape(patch.create, current, true);
        } else if (differs(current, synced_.shapes[*found])) {
            patch.update.shapes.push_back(current);
        }
    }
    for (const auto& previous : synced_.shapes) {
        const int id = previous.id.value_or(-1);
        if (id >= 0 && !currentShapeIds.contains(id)) {
            patch.remove.shapes.push_back(previous);
        }
    }

    QHash<int, qsizetype> syncedTracks;
    for (qsizetype i = 0; i < synced_.tracks.size(); ++i) {
        const int id = synced_.tracks[i].id.value_or(-1);
        if (id >= 0 && !syncedTracks.contains(id)) {
            syncedTracks.insert(id, i);
        }
    }
    QSet<int> currentTrackIds;
    for (const auto& current : data_.tracks) {
        const int id = current.id.value_or(-1);
        if (id < 0) {
            patch.create.tracks.push_back(Track::fromJson(stripped(current)));
            continue;
        }
        currentTrackIds.insert(id);
        const auto found = syncedTracks.constFind(id);
        if (found == syncedTracks.constEnd()) {
            patch.create.tracks.push_back(Track::fromJson(stripped(current)));
        } else if (differs(current, synced_.tracks[*found])) {
            patch.update.tracks.push_back(current);
        }
    }
    for (const auto& previous : synced_.tracks) {
        const int id = previous.id.value_or(-1);
        if (id >= 0 && !currentTrackIds.contains(id)) {
            patch.remove.tracks.push_back(previous);
        }
    }

    QHash<int, qsizetype> syncedTags;
    for (qsizetype i = 0; i < synced_.tags.size(); ++i) {
        const int id = synced_.tags[i].id.value_or(-1);
        if (id >= 0 && !syncedTags.contains(id)) {
            syncedTags.insert(id, i);
        }
    }
    QSet<int> currentTagIds;
    for (const auto& current : data_.tags) {
        const int id = current.id.value_or(-1);
        if (id < 0) {
            Tag copy = current;
            copy.id.reset();
            patch.create.tags.push_back(copy);
            continue;
        }
        currentTagIds.insert(id);
        const auto found = syncedTags.constFind(id);
        if (found == syncedTags.constEnd()) {
            patch.create.tags.push_back(Tag::fromJson(stripped(current)));
        } else if (differs(current, synced_.tags[*found])) {
            patch.update.tags.push_back(current);
        }
    }
    for (const auto& previous : synced_.tags) {
        const int id = previous.id.value_or(-1);
        if (id >= 0 && !currentTagIds.contains(id)) {
            patch.remove.tags.push_back(previous);
        }
    }

    return patch;
}

bool AnnotationModel::PatchSet::any() const
{
    return hasCreate() || hasUpdate() || hasRemove();
}

bool AnnotationModel::PatchSet::hasCreate() const
{
    return !create.shapes.isEmpty() || !create.tracks.isEmpty() || !create.tags.isEmpty();
}

bool AnnotationModel::PatchSet::hasUpdate() const
{
    return !update.shapes.isEmpty() || !update.tracks.isEmpty() || !update.tags.isEmpty();
}

bool AnnotationModel::PatchSet::hasRemove() const
{
    return !remove.shapes.isEmpty() || !remove.tracks.isEmpty() || !remove.tags.isEmpty();
}

bool AnnotationModel::undo()
{
    if (!undoStack_.canUndo()) {
        return false;
    }
    undoStack_.undo();
    return true;
}

bool AnnotationModel::redo()
{
    if (!undoStack_.canRedo()) {
        return false;
    }
    undoStack_.redo();
    return true;
}

void AnnotationModel::setSelection(const QSet<QString>& keys)
{
    if (selection_ == keys) {
        return;
    }
    selection_ = keys;
    emit selectionChanged();
}

void AnnotationModel::selectOnly(const QString& key)
{
    setSelection({key});
}

void AnnotationModel::toggleSelection(const QString& key)
{
    QSet<QString> next = selection_;
    if (next.contains(key)) {
        next.remove(key);
    } else {
        next.insert(key);
    }
    setSelection(next);
}

void AnnotationModel::clearSelection()
{
    setSelection({});
}

Shape* AnnotationModel::shapeById(int id)
{
    for (auto& shape : data_.shapes) {
        if (shape.id.value_or(0) == id) {
            return &shape;
        }
    }
    return nullptr;
}

const Shape* AnnotationModel::shapeById(int id) const
{
    for (const auto& shape : data_.shapes) {
        if (shape.id.value_or(0) == id) {
            return &shape;
        }
    }
    return nullptr;
}

Track* AnnotationModel::trackById(int id)
{
    for (auto& track : data_.tracks) {
        if (track.id.value_or(0) == id) {
            return &track;
        }
    }
    return nullptr;
}

const Track* AnnotationModel::trackById(int id) const
{
    for (const auto& track : data_.tracks) {
        if (track.id.value_or(0) == id) {
            return &track;
        }
    }
    return nullptr;
}

Tag* AnnotationModel::tagById(int id)
{
    for (auto& tag : data_.tags) {
        if (tag.id.value_or(0) == id) {
            return &tag;
        }
    }
    return nullptr;
}

const Tag* AnnotationModel::tagById(int id) const
{
    for (const auto& tag : data_.tags) {
        if (tag.id.value_or(0) == id) {
            return &tag;
        }
    }
    return nullptr;
}

} // namespace cvat
