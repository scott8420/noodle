#pragma once
// ImageStore -- s014: ideas' pictures, loaded once and kept (R1.4 / R1.5).
//
// An idea's image is a path relative to the map's bundle (model::ImageRef);
// this turns it into pixels for the views that paint blocks (Canvas, Space's
// billboards, the Board's faces, picture exports, the fly-through) and the
// hint card. One store for the process: Noodle has one map open, and the
// views already share BlockPaint the same way.
//
//   set_root(dir)   where the map's images live now: its bundle, or for an
//                   unsaved map the scratch folder (io::unsaved_dir) that
//                   pictures are copied into until Save takes them across.
//                   The Shell keeps it current.
//   file(i)         the absolute path of i's picture ("" if none / no root)
//   thumb(i)        the picture for its block (fits kThumbMaxW x kThumbMaxH)
//   card(i)         the bigger one for the hint card (kCardImgW x kCardImgH)
//   missing(i)      it names a picture that isn't there or won't load
//
// Loaded with GdkPixbuf at the size it is drawn at (x2), converted to a Cairo
// surface by hand (premultiplied ARGB32), cached by path + size + the file's
// modified time -- so a file changed on disk is read again, and one that
// failed is not retried every frame. Nothing is written to thumbs/: the
// cache is in memory and costs one decode per picture per run.
#include "BlockPaint.hpp"
#include "model/Map.hpp"

#include <filesystem>
#include <map>
#include <string>

namespace noodle {

class ImageStore {
public:
    void set_root(std::filesystem::path dir);
    const std::filesystem::path& root() const { return m_root; }

    std::filesystem::path file(const model::Idea& i) const;
    paint::Picture thumb(const model::Idea& i);
    paint::Picture card(const model::Idea& i);
    bool missing(const model::Idea& i);
    // A key that changes when what thumb(i) shows changes (the Space view's
    // texture cache folds it in).
    std::string key(const model::Idea& i) const;

    void clear() { m_cache.clear(); }

private:
    paint::Picture load(const model::Idea& i, double max_w, double max_h);

    struct Entry {
        std::filesystem::file_time_type mtime{};
        paint::Picture pic;
    };
    std::filesystem::path         m_root;
    std::map<std::string, Entry>  m_cache;   // "<abs path>|<max_w>"
};

ImageStore& images();

}  // namespace noodle
