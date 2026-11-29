#pragma once
// model::Hops -- distances over threads, computed parentage, and the kind
// guess (R1.6). GTK-free, pure functions of the Map.
//
// Threads are undirected and "parent" is never stored (ARCHITECTURE, Thread):
// given a focus, an idea's parents are its neighbours one hop nearer the focus.
// Change the focus and the same threads read differently -- nothing in the
// data moves.
#include "model/Map.hpp"

#include <map>
#include <optional>
#include <vector>

namespace noodle::model {

// BFS over threads from every source at hop 0. Unreached ideas are absent
// (R4.6: the layout puts them far back, faint).
std::map<Uuid, int> hops_from(const Map& m, const std::vector<Uuid>& sources);

// Hop distance from the nearest Core idea; nullopt if no Core is reachable.
std::optional<int> hops_to_core(const Map& m, const Uuid& idea);

// The neighbours of `idea` one hop nearer `focus`. Empty for the focus itself
// and for ideas the focus does not reach. Heaviest thread first, then by
// creation order, so the layout's "weighted midpoint" is deterministic.
std::vector<Uuid> parents(const Map& m, const Uuid& focus, const Uuid& idea);

// R1.6 + ARCHITECTURE decision 4: the kind for a NEW idea.
//   made off nothing                         -> Core
//   made off `from`: d = from's hops to core, -> d+1 == 1 ? Part : Embellishment
//   `from` reaches no Core                   -> Part  (from acts as the root)
//   `from` is a Container                    -> Part  (a container is a place,
//                                               not a step away from a thought)
// Measured to the nearest Core, NOT to the focus: the same gesture gives the
// same kind wherever the camera happens to be.
Kind guess_kind(const Map& m, const Uuid& from);

}  // namespace noodle::model
