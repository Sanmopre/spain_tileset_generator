#pragma once
// The list of tiles that an unfinished layer has already written, so that --resume continues instead of starting over.
// One line per tile, written after its file: a line cut short by the stop is ignored, and so is a tile whose file does
// not have the size that was noted. The key says what the tiles were made from; with another key nothing is reused.

#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>

#include "common.hpp"

namespace st {

class TileJournal {
public:
    struct Entry {
        Region region;
        size_t vertices = 0, triangles = 0, bytes = 0;  // bytes 0: there is no tile here (no elevation data)
    };

    // Reads what a run with the same key left in `file`, or starts an empty journal.
    TileJournal(const fs::path& file, const std::string& key, bool resume) : file_(file) {
        const std::string head = "tiles 1 " + key;
        if (resume) {
            std::ifstream in(file_, std::ios::binary);
            std::string line;
            if (std::getline(in, line) && line == head)
                while (std::getline(in, line)) {
                    if (line.empty() || line.back() != ';') continue;
                    std::istringstream s(line);
                    std::string path;
                    Entry e;
                    Region& r = e.region;
                    if (s >> path >> e.bytes >> e.vertices >> e.triangles >> r.w >> r.s >> r.e >> r.n >> r.lo >> r.hi) done_[path] = e;
                }
        }
        fs::create_directories(file_.parent_path());
        out_.open(file_, std::ios::binary | (done_.empty() ? std::ios::trunc : std::ios::app));
        out_.precision(17);
        if (done_.empty()) out_ << head << "\n";
        else out_ << "\n";  // the last line may have been cut short
        out_.flush();
    }

    size_t size() const { return done_.size(); }

    // The tile of an earlier run, or null when it has to be made.
    const Entry* find(const std::string& path, const fs::path& tile) const {
        auto it = done_.find(path);
        if (it == done_.end()) return nullptr;
        std::error_code ec;
        if (it->second.bytes && (fs::file_size(tile, ec) != it->second.bytes || ec)) return nullptr;
        return &it->second;
    }

    void add(const std::string& path, const Entry& e) {
        const Region& r = e.region;
        std::lock_guard lock(mutex_);
        out_ << path << ' ' << e.bytes << ' ' << e.vertices << ' ' << e.triangles << ' ' << r.w << ' ' << r.s << ' ' << r.e << ' ' << r.n
             << ' ' << r.lo << ' ' << r.hi << " ;\n";
        out_.flush();
        if (!out_) throw std::runtime_error("cannot write " + file_.string() + " (is the disk full?)");
    }

    void finish() {
        out_.close();
        std::error_code ec;
        fs::remove(file_, ec);
    }

private:
    fs::path file_;
    std::map<std::string, Entry> done_;
    std::ofstream out_;
    std::mutex mutex_;
};

}  // namespace st
