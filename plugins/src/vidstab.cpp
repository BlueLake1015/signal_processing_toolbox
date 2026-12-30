#include <XvSignal/XvSigPlugin.hpp>

extern "C" {
#include <libvidstab.h>
}

#include <cstdlib>
#include <cstring>
#include <unordered_set>

// vsMotionDetection() of version 1.1.2 loses about 1 kB with every picture. The library lets programs
// replace its memory functions; these ones remember what was allocated while a Watch exists, and free
// what is left of it.
struct Watch {
    Watch() { current = this; }
    ~Watch()
    {
        current = nullptr;
        for (void *p : blocks)
            std::free(p);
    }
    static void *allocate(size_t size, bool zero)
    {
        void *p = zero ? std::calloc(1, size) : std::malloc(size);
        if (p && current)
            current->blocks.insert(p);
        return p;
    }
    static void release(void *p)
    {
        if (last)
            last->blocks.erase(p);
        std::free(p);
    }
    std::unordered_set<void *> blocks;
    static thread_local Watch *current, *last;
};
thread_local Watch *Watch::current = nullptr, *Watch::last = nullptr;

static int32_t useOwnMemory()
{
    vs_malloc = [](size_t size) { return Watch::allocate(size, false); };
    vs_zalloc = [](size_t size) { return Watch::allocate(size, true); };
    vs_realloc = [](void *old, size_t size) {
        void *p = std::realloc(old, size);
        if (p && Watch::last && Watch::last->blocks.erase(old))
            Watch::last->blocks.insert(p);
        return p;
    };
    vs_free = Watch::release;
    return 1;
}

class Stabilize : public xvsig::Instance {
public:
    ~Stabilize() override
    {
        if (m_ready) {
            vsMotionDetectionCleanup(&m_detect);
            vsTransformDataCleanup(&m_transform);
        }
    }
    void start() override
    {
        VSFrameInfo info;
        if (!vsFrameInfoInit(&info, task().src.width, task().src.height, task().src.format == XVSIG_PIX_I444 ? PF_YUV444P : PF_YUV420P))
            xvsig::fail("the picture is too small");
        VSMotionDetectConfig detect = vsMotionDetectGetDefaultConfig("xvsignal");
        detect.shakiness = int(number("shakiness", 5));
        detect.accuracy = int(number("accuracy", 15));
        if (vsMotionDetectInit(&m_detect, &detect, &info) != VS_OK)
            xvsig::fail("the motion detection cannot start");
        VSTransformConfig transform = vsTransformGetDefaultConfig("xvsignal");
        transform.smoothing = int(1 + number("strength", 0.5) * 60);
        transform.interpolType = VS_BiCubic;
        transform.crop = number("black", 0) != 0 ? VSCropBorder : VSKeepBorder;
        transform.optZoom = 0;
        transform.zoom = number("zoom", 0);
        if (vsTransformDataInit(&m_transform, &transform, &info, &info) != VS_OK) {
            vsMotionDetectionCleanup(&m_detect);
            xvsig::fail("the correction cannot start");
        }
        m_average = VSSlidingAvgTrans{};
        m_ready = true;
    }
    static VSFrame wrap(const XvSigFrame &f)
    {
        VSFrame frame{};
        for (int p = 0; p < 3; ++p)
            frame.data[p] = static_cast<uint8_t *>(f.data[p]), frame.linesize[p] = int(f.stride[p]);
        return frame;
    }
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;
        VSFrame in = wrap(*src);
        VSTransform motion;
        {
            Watch watch;
            Watch::last = &watch;
            LocalMotions motions;
            const int result = vsMotionDetection(&m_detect, &motions, &in);
            if (result == VS_OK) {
                motion = vsMotionsToTransform(&m_transform, &motions, nullptr);
                vs_vector_del(&motions);
            }
            Watch::last = nullptr;
            if (result != VS_OK)
                xvsig::fail("the motion detection failed");
        }
        const XvSigFrame dst = begin();
        VSFrame out = wrap(dst);
        vsTransformPrepare(&m_transform, &in, &out);
        motion = vsLowPassTransforms(&m_transform, &m_average, &motion);
        vsDoTransform(&m_transform, motion);
        vsTransformFinish(&m_transform);
        commit();
    }

private:
    VSMotionDetect m_detect{};
    VSTransformData m_transform{};
    VSSlidingAvgTrans m_average{};
    bool m_ready = false;
};

XVSIG_PLUGIN("vidstab", "1.1.2", "GPL-2.0-or-later", "vid.stab: steadies shaky video",
             {xvsig::videoOp<Stabilize>("stabilize", 60, "strength=0..1 (0.5)\nshakiness=1..10 (5)\naccuracy=1..15 (15)\nzoom=-100..100 (0) percent\nblack=0|1 (0) 1: black instead of old borders", {XVSIG_PIX_I420, XVSIG_PIX_I444})},
             useOwnMemory)
