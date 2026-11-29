#pragma once
// model::outline -- the Outline and Board views' order (M7, s011). GTK-free,
// selftested.
//
// ARCHITECTURE: "Outline = hop order from the focus, grouped by container."
// Threads are undirected and parentage is computed (Hops.hpp), so the outline
// is a READING of the map, not a stored tree: change the focus and the same
// threads read as a different outline. Nothing here writes.
//
//   * Levels, filters, lifted threads and the focus rule are Layout's own
//     (Layout::graph) -- the outline and the 3D view never disagree about
//     what a container holds or which idea is a level's focus.
//   * In a level, the focus is the first root; an idea's outline parent is
//     its neighbour one hop nearer that root (heaviest thread, then creation
//     order -- the same tie rule as model::parents). Siblings in creation
//     order.
//   * Clusters the focus cannot reach follow, each under its own root, marked
//     unreached (the Space view puts them far back, faint: R4.6).
//   * A container's children are its MEMBERS first (its own level, laid out
//     the same way round its own focus), then its thread-children.
//   * A view's Filter hides kinds exactly as in Layout: a hidden idea is gone
//     with its threads; a hidden container's members move up a level.
#include "model/Map.hpp"

#include <map>
#include <vector>

namespace noodle::model::outline {

struct Tree {
    std::map<Uuid, std::vector<Uuid>> kids;   // "" = the roots; every shown idea has an entry
    std::map<Uuid, Uuid>  parent;             // outline parent ("" = a root)
    std::map<Uuid, int>   hop;                // hops from its cluster's root in its level
    std::map<Uuid, bool>  reached;            // in the cluster of its level's focus
    std::map<Uuid, bool>  member;             // a child because it is INSIDE its parent (else by a thread)
    Uuid                  focus;              // the top level's focus ("" if the map is empty)

    std::vector<Uuid> order() const;          // depth first: the Board's order, the outline read top to bottom
    int depth(const Uuid& id) const;          // 0 = a root
    bool shows(const Uuid& id) const { return parent.contains(id); }
};

Tree build(const Map& m, const ViewId& view);

// For the filter popover: how many ideas of each kind (all of them), and how
// many the view's filter hides.
std::map<Kind, int> kind_counts(const Map& m);
int hidden_count(const Map& m, const ViewId& view);

// The two presets the filter popover offers beside the per-kind switches.
Filter everything();
Filter cores_only();          // hides Parts and Embellishments (containers stay: they are places)
Filter no_embellishments();   // R5.1 "hide embellishments"

}  // namespace noodle::model::outline
