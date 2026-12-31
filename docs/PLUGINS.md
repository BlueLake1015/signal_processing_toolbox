# Adding a library

XvSignal calls other libraries through plugins: one DLL or `.so` for each library, in the folder
`xvsignal` next to XvSignal. A plugin contains only glue. XvSignal converts pixel formats, sizes,
colours, sample formats, sample rates and block sizes, so that the glue only has to know the one
format that its library likes best.

## Example

`plugins/src/blurlib.cpp`:

```cpp
#include <XvSignal/XvSigPlugin.hpp>
#include <blurlib.h>

class Blur : public xvsig::Instance {
    void video(const XvSigFrame *src, const XvSigFrame *) override
    {
        if (!src)
            return;                        // end of the stream: return what was held back, if anything
        const XvSigFrame dst = begin();    // memory for the result
        if (!blurlib_run(src->data[0], src->stride[0], dst.data[0], dst.stride[0], src->width, src->height, number("strength", 0.5)))
            xvsig::fail("blurlib failed"); // becomes the error message of the caller
        commit();
    }
};

XVSIG_PLUGIN("blurlib", "1.2", "MIT", "A library that blurs",
             {xvsig::videoOp<Blur>("blur", 20, "strength=0..1 (0.5)", {XVSIG_PIX_BGRA})})
```

`plugins/CMakeLists.txt`:

```cmake
xvsig_library(blurlib blurlib.h blurlib)                 # header and library in deps/
xvsig_plugin(blurlib IF xvlib_blurlib LIBS xvlib_blurlib) # GPL after the name if it is under the GPL
```

If vcpkg has the library, add its name to `plugins/vcpkg.json`. Otherwise add it as a submodule in
`plugins/third_party` or a step in `scripts/get_libraries.sh`.

`ctest -R library_` then tests the new plugin without further work: it goes through the catalog and
tries every library, every operation, and every choice such as `method=a|b|c`.

## What an operation declares

| | |
|---|---|
| Name | One of those in `XvSigFilter.h`, so that programs can exchange libraries |
| Rank | The highest one is used when the program does not ask for a library. 0: only by name |
| Parameters | One line each. A list like `a\|b\|c` is tested. Unknown names are refused with this text |
| Formats | What the library understands, best first. `{}`: everything |
| `XVSIG_OP_RESIZES` | The result can have another size |
| `XVSIG_OP_COLORS` | The library converts colours itself: `task().src.color` and `task().dst.color` |
| `XVSIG_OP_LINEAR` | For tone mapping: linear light in and out, 1.0 is the white of SDR |
| `XVSIG_OP_HALF_PIXEL` | The result is half a pixel off, as with filters that double the rows |
| `XVSIG_OP_REFERENCE` | Needs a second picture or sound |
| `XVSIG_OP_NO_OUTPUT` | Only returns values, with `value("name", v)` |
| `XVSIG_OP_MONO` | One instance for each channel |
| `XVSIG_OP_RESAMPLES` | Changes the sample rate |
| Sample rate, block | If the library only works with certain ones, such as 48000 and 480 |

A filter can return no picture, or several: call `begin()` and `commit()` as often as necessary.
`begin(frame)` with a size or format of its own makes XvSignal scale and convert the result.
Data files are found with `dataFile("name")`.

The interface between XvSignal and plugins is plain C (`XvSigPlugin.h`). A plugin can therefore be
built with another compiler than the program, which is how the Windows version gets the libraries that
Visual Studio cannot compile.

## Plugins that the core uses

`opencv` sharpens, reduces noise, and compares pictures with more than 8 bits. Without it, these options of
`XvSigVideo` return an error that says so. `opencolorio` applies tables of colours, such as those for HDR. Without
it Little CMS does the same, but slower. Everything else in the core works without plugins.

## Licences

- The licence of each library is in the catalog, and `cmake --install` collects the texts of all of them
  in `share/doc/XvSignal/licenses`; for Android they are in `dist/android/licenses`, and for the four plugins
  built with MinGW in `licenses` next to them. Pass on those of the plugins that you ship.
- **GPL and AGPL**: only built with `-DXVSIG_GPL=ON`, and never chosen automatically. A program that is
  passed on together with such a plugin has to be under the GPL as well.
- **LGPL** (FFmpeg, GStreamer, libplacebo, soxr, SoundTouch, libvips): each of them is in a file of its
  own that users can replace with one they built themselves. That is what the LGPL asks for, together
  with its text and the source of the library, whose exact versions are in `plugins/vcpkg.json`,
  `scripts/get_libraries.sh` and the submodules.
- DeepFilterNet contains about a hundred Rust packages under permissive licences. Their texts are not
  collected; `cargo about` can do that.
