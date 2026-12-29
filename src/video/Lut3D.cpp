#include "Lut3D.h"

#include "../common/Error.h"

#include <cmath>
#include <locale>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

using namespace xvsig;

static XvSigResult create(int size, const float *rgb, const float *low, const float *high, XvSigLut3D **result)
{
    if (size < 2 || size > 256)
        return fail(XVSIG_ERR_INVALID, "a 3D LUT has 2 to 256 steps, not %d", size);
    auto lut = std::make_unique<XvSigLut3D>();
    lut->size = size;
    const size_t count = size_t(size) * size_t(size) * size_t(size);
    float *data = lut->data.reserve(count * 4);
    for (size_t i = 0; i < count; ++i) {
        for (size_t k = 0; k < 3; ++k) {
            if (!std::isfinite(rgb[i * 3 + k]))
                return fail(XVSIG_ERR_INVALID, "the 3D LUT contains a value that is not a number");
            data[i * 4 + k] = rgb[i * 3 + k];
        }
        data[i * 4 + 3] = 0;
    }
    for (int k = 0; k < 3; ++k) {
        if (!(high[k] > low[k]))
            return fail(XVSIG_ERR_INVALID, "the 3D LUT has an empty domain");
        lut->low[k] = low[k];
        lut->high[k] = high[k];
    }
    *result = lut.release();
    return XVSIG_OK;
}

XvSigResult xvSigLut3DCreate(int32_t size, const float *rgb, XvSigLut3D **lut)
{
    if (!rgb || !lut)
        return fail(XVSIG_ERR_INVALID, "NULL argument");
    *lut = nullptr;
    const float low[3] = {0, 0, 0}, high[3] = {1, 1, 1};
    return guarded([&] { return create(size, rgb, low, high, lut); });
}

XvSigResult xvSigLut3DParseCube(const char *text, size_t length, XvSigLut3D **lut)
{
    if (!text || !lut)
        return fail(XVSIG_ERR_INVALID, "NULL argument");
    *lut = nullptr;
    return guarded([&] {
        std::istringstream file(std::string(text, length));
        std::vector<float> values;
        float low[3] = {0, 0, 0}, high[3] = {1, 1, 1};
        int size = 0, number = 0;
        for (std::string line; std::getline(file, line);) {
            ++number;
            std::istringstream words(line);
            words.imbue(std::locale::classic()); // a decimal point in every country
            std::string word;
            if (!(words >> word) || word[0] == '#' || word == "TITLE")
                continue;
            bool ok = true;
            if (word == "LUT_3D_SIZE") {
                ok = bool(words >> size) && size >= 2 && size <= 256;
            } else if (word == "DOMAIN_MIN") {
                ok = bool(words >> low[0] >> low[1] >> low[2]);
            } else if (word == "DOMAIN_MAX") {
                ok = bool(words >> high[0] >> high[1] >> high[2]);
            } else if (word == "LUT_3D_INPUT_RANGE") {
                float a = 0, b = 1;
                ok = bool(words >> a >> b);
                for (int k = 0; k < 3; ++k)
                    low[k] = a, high[k] = b;
            } else if (word == "LUT_1D_SIZE") {
                return fail(XVSIG_ERR_UNSUPPORTED, "this .cube file contains a 1D LUT");
            } else if ((word[0] >= '0' && word[0] <= '9') || word[0] == '-' || word[0] == '+' || word[0] == '.') {
                std::istringstream row(line);
                row.imbue(std::locale::classic());
                float v[3];
                ok = bool(row >> v[0] >> v[1] >> v[2]);
                values.insert(values.end(), v, v + 3);
            } // else a keyword of a program that is not needed
            if (!ok)
                return fail(XVSIG_ERR_INVALID, "line %d of the .cube file is wrong", number);
        }
        const size_t expected = size_t(size) * size_t(size) * size_t(size) * 3;
        if (size == 0 || values.size() != expected)
            return fail(XVSIG_ERR_INVALID, "the .cube file has %zu values instead of %zu", values.size(), expected);
        return create(size, values.data(), low, high, lut);
    });
}

void xvSigLut3DDestroy(XvSigLut3D *lut)
{
    delete lut;
}
