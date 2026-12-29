// PlayerResource.cpp — Resource management: unload, findMotion, layerId
// Split from Player.cpp for maintainability.
//
#include <algorithm>
#include <set>
#include "PlayerInternal.h"
#include "SourceCache.h"

using namespace motion::internal;

namespace motion {

    // --- Resource management ---
    void Player::unload(ttstr name) {
        const auto key = detail::narrow(name);
        if(key.empty()) {
            return;
        }

        auto &motions = _runtime->motionsByKey;
        auto target = motions.find(key);
        if(target == motions.end()) {
            target = std::find_if(
                motions.begin(), motions.end(),
                [&](const auto &entry) { return entry.second->path == key; });
        }
        const auto active = _runtime->activeMotion;
        auto removed = target != motions.end()
            ? target->second
            : (active && active->path == key ? active : nullptr);
        // Modules attached directly by EmotePlayer need not have a cache key.
        if(!removed && active) {
            for(const auto &entry : active->attachedSnapshots) {
                if(entry && entry->path == key) {
                    removed = entry;
                    break;
                }
            }
        }
        if(removed) {
            for(auto it = motions.begin(); it != motions.end();) {
                if(it->second == removed)
                    it = motions.erase(it);
                else
                    ++it;
            }
            if(active == removed) {
                // Keep script variables on named unload. Release node layer IDs
                // and clear the active clip before the snapshot goes away.
                activateMotion(*_runtime, nullptr, &_resourceManagerNative);
                _runtime->playingTimelineLabels.clear();
                _project.Clear();
            } else if(active) {
                auto &attached = active->attachedSnapshots;
                attached.erase(std::remove(attached.begin(), attached.end(), removed),
                               attached.end());
            }
        }
        if(_runtime->sourceCacheNative) {
            _runtime->sourceCacheNative->eraseSource(name);
        }
    }

    void Player::unloadAll() {
        activateMotion(*_runtime, nullptr, &_resourceManagerNative);
        _project.Clear();
        _runtime->motionsByKey.clear();
        if(_runtime->sourceCacheNative) {
            _runtime->sourceCacheNative->clearCache();
        }
        _runtime->playingTimelineLabels.clear();
        _runtime->layerIdsByName.clear();
        _runtime->layerNamesById.clear();
        _resourceManagerNative.clearCache();
        _runtime->lastCanvas.Clear();
        _runtime->lastViewParam.Clear();
        _runtime->drawAffineMatrix = { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
        _variableKeys.Clear();
        _variableValues.clear();
        _variableAnimators.clear();
        clearControllerAnimatorStateLike_0x671228();
        _evalResultValues.clear();
        _evalResultList.clear();
        _evalResultListIndex.clear();
        _mirrorPositiveCache.clear();
        _mirrorNegativeCache.clear();
        _motionKey.Clear();
    }

    bool Player::isExistMotion(ttstr name) {
        return static_cast<bool>(
            resolveMotion(*_runtime, name, &_resourceManagerNative));
    }

    tTJSVariant Player::findMotion(ttstr name) {
        const auto snapshot =
            resolveMotion(*_runtime, name, &_resourceManagerNative);
        if(!snapshot) {
            return {};
        }

        activateMotion(*_runtime, snapshot);
        _motionKey = name;
        syncVariableKeysFromActiveMotion();
        return snapshot->moduleValue;
    }

    tjs_int Player::requireLayerId(ttstr name) {
        const auto key = detail::narrow(name);
        // Aligned to libkrkr2.so: after eager Player_buildNodeTree, the
        // label map is authoritative for any loaded motion; an empty
        // nodeLabelMap simply means no motion is loaded yet.
        if(_runtime) {
            if(const auto it = _runtime->nodeLabelMap.find(key);
               it != _runtime->nodeLabelMap.end()) {
                const auto nodeIndex = it->second;
                if(nodeIndex >= 0 &&
                   nodeIndex < static_cast<int>(_runtime->nodes.size()) &&
                   _runtime->nodes[nodeIndex].layerId1 != 0) {
                    return _runtime->nodes[nodeIndex].layerId1;
                }
            }
        }
        return _resourceManagerNative.requireLayerIdForName(name);
    }

    void Player::releaseLayerId(tjs_int id) {
        _resourceManagerNative.releaseLayerId(id);
    }


} // namespace motion
