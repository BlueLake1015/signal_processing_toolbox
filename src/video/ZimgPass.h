#pragma once

#include "Color.h"
#include "RowAccess.h"

#include <zimg.h>

#include <map>
#include <memory>
#include <mutex>
#include <tuple>
#include <vector>

namespace xvsig {

// What a thread needs to run a ZimgPass
struct ZimgScratch {
    AlignedBuffer<uint8_t> memory;
    RowAccess input, output;
};

// Converts a picture with zimg: scaling, colour, chroma, depth, dither; in strips, so that several
// threads can work on it. The result does not depend on how it is divided.
class ZimgPass {
public:
    struct Side {
        const FormatInfo *format;
        XvSigColor color; // resolved
        int width, height;
        bool alpha;
    };
    struct Settings {
        double cropX = 0, cropY = 0, cropWidth = 0, cropHeight = 0; // of the source, in pixels
        int filter = XVSIG_FILTER_BICUBIC, chromaFilter = XVSIG_FILTER_BILINEAR;
        double filterA = 0, filterB = 0;
        int dither = XVSIG_DITHER_NONE;
        double sdrWhite = 203;
        bool fast = false;
    };

    void configure(const Side &src, const Side &dst, const Settings &settings);

    // False if the picture has to be converted in one piece
    bool canSplit() const { return m_canSplit; }
    // Rows of the source above and below a strip that influence it, if the size does not change
    int margin() const { return m_margin; }
    bool scales() const { return m_scaleX || m_scaleY; }

    // Converts the rows y0 to y1 (multiples of 2 or the end) of the destination. The view of the
    // source may contain only these rows and the margin.
    void run(int y0, int y1, const View &src, const View &dst, ZimgScratch &scratch);

private:
    struct FreeGraph {
        void operator()(zimg_filter_graph *graph) const { zimg_filter_graph_free(graph); }
    };
    struct Graph {
        std::unique_ptr<zimg_filter_graph, FreeGraph> graph;
        size_t memory = 0;
        unsigned inputLines = 0, outputLines = 0;
    };
    const Graph &graph(int dstRows, int srcRows, double activeTop, double activeHeight);

    Side m_src{}, m_dst{};
    Settings m_settings;
    int m_srcWidth = 0, m_srcHeight = 0, m_dstWidth = 0, m_dstHeight = 0; // rounded up for the chroma
    bool m_scaleX = false, m_scaleY = false, m_rowByRow = false, m_canSplit = true;
    int m_margin = 0;
    std::mutex m_mutex;
    std::map<std::tuple<int, int, double, double>, std::unique_ptr<Graph>> m_graphs;
};

} // namespace xvsig
