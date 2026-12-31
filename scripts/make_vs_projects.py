#!/usr/bin/env python3
"""Writes the solutions for Visual Studio 2022 and 2026 and the projects in vs/.

    python scripts\\make_vs_projects.py            on Windows, after scripts\\get_libraries.ps1
    python scripts/make_vs_projects.py --check     do the projects still fit the source? Works everywhere

Run it after adding or removing a source file or changing a CMakeLists.txt. The settings come from
CMake, which describes in its "file API" how it would build every target. On Linux,
scripts/build_windows_remote.sh -p does all this on a Windows PC. Who only uses the solutions needs
neither CMake nor Python.
"""
import json
import os
import re
import shutil
import subprocess
import sys
import uuid
from collections import Counter
from pathlib import Path, PurePosixPath
from xml.sax.saxutils import escape

ROOT = Path(__file__).resolve().parent.parent
VS = ROOT / "vs"
BUILD = ROOT / "build-vsgen"
VCPKG = "deps/installed-x64-windows/x64-windows-xv/"
SOLUTIONS = {"2022": ("17", "17.14.36001.1"), "2026": ("18", "18.0.11222.15")}
NAMESPACE = uuid.UUID("6f1d9a52-7c0e-4b8e-9d0b-0c6a4f7b2e10")
# Plugins that Visual Studio cannot build, see docs/LIBRARIES.md
ELSEWHERE = {"liquid", "webrtc", "vmaf", "libplacebo", "vips", "imagemagick", "deepfilter", "juce", "faust", "gstreamer"}
KINDS = {"EXECUTABLE": "Application", "SHARED_LIBRARY": "DynamicLibrary", "MODULE_LIBRARY": "DynamicLibrary", "STATIC_LIBRARY": "StaticLibrary"}
ARCH = {"/arch:AVX": "AdvancedVectorExtensions", "/arch:AVX2": "AdvancedVectorExtensions2", "/arch:AVX512": "AdvancedVectorExtensions512"}


def guid(name):
    return "{" + str(uuid.uuid5(NAMESPACE, name)).upper() + "}"


# ---- what CMake says ------------------------------------------------------------------------------

def run_cmake():
    where = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer/vswhere.exe"
    studio = subprocess.run([where, "-version", "[17.0,18.0)", "-products", "*", "-property", "installationPath"], capture_output=True, text=True, check=True).stdout.split("\n")[0].strip()
    cmake = shutil.which("cmake") or str(Path(studio) / "Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe")
    query = BUILD / ".cmake/api/v1/query"
    query.mkdir(parents=True, exist_ok=True)
    (query / "codemodel-v2").touch()
    subprocess.run([cmake, "--preset", "vs2022", "-B", str(BUILD), "-DXVSIG_GPL=ON"], cwd=ROOT, check=True, stdout=subprocess.DEVNULL)


class Model:
    def __init__(self):
        reply = BUILD / ".cmake/api/v1/reply"
        index = json.loads(sorted(reply.glob("index-*.json"))[-1].read_text())
        model = json.loads((reply / next(o["jsonFile"] for o in index["objects"] if o["kind"] == "codemodel")).read_text())
        self.source = model["paths"]["source"].rstrip("/") + "/"
        release = next(c for c in model["configurations"] if c["name"] == "Release")
        self.targets = {t["name"]: json.loads((reply / t["jsonFile"]).read_text()) for t in release["targets"]}
        self.names = {t["id"]: t["name"] for t in release["targets"]}
        self.plugins = {}
        for line in (BUILD / "plugins/plugins.txt").read_text().splitlines():
            name, gpl, *files = line.split("|")
            self.plugins[name] = (gpl == "TRUE", [self.path(f) for f in files if f])

    def path(self, text):
        """Relative to the project, with /"""
        text = text.replace("\\", "/")
        if text.lower().startswith(self.source.lower()):
            return text[len(self.source):]
        if re.match(r"[A-Za-z]:/", text):
            raise SystemExit(f"{text} is outside the project")
        return text


# ---- projects --------------------------------------------------------------------------------------

def item(path):
    return "..\\" + path.replace("/", "\\")


def macro(path):
    if path.startswith(VCPKG):
        return "$(XvLibraries)" + path[len(VCPKG):].replace("/", "\\")
    return "$(XvRoot)" + path.replace("/", "\\")


class Settings:
    """How a group of files is compiled"""

    def __init__(self, model, group):
        text = " ".join(f["fragment"] for f in group.get("compileCommandFragments", []))
        text = re.sub(r"/FI\s*(\S+)", lambda m: "/FI" + model.path(m[1]), text)
        words = text.split()
        self.language = group["language"]
        self.defines = [d["define"] for d in group.get("defines", []) if not d["define"].endswith("_EXPORTS") and not d["define"].startswith("XVSIG_PLUGIN_NAMES")]
        self.includes = [macro(model.path(i["path"])) for i in group.get("includes", []) if not i.get("isSystem")]
        self.system = [macro(model.path(i["path"])) for i in group.get("includes", []) if i.get("isSystem")]
        self.xml = {}
        self.options = []
        known = re.compile(r"[-/](D(WIN32|_WINDOWS|NDEBUG)|EHsc|O2|Ob2|MT|MP|external:(anglebrackets|W0))$")
        for word in words:
            if m := re.match(r"[-/]std:c(\+\+)?(\d+)$", word):
                self.xml["LanguageStandard" if m[1] else "LanguageStandard_C"] = ("stdcpp" if m[1] else "stdc") + m[2]
            elif m := re.match(r"[-/]W([0-4])$", word):
                self.xml["WarningLevel"] = "TurnOffAllWarnings" if m[1] == "0" else "Level" + m[1]
            elif m := re.match(r"[-/]wd(\d+)$", word):
                self.xml["DisableSpecificWarnings"] = m[1] + ";%(DisableSpecificWarnings)"
            elif word in ARCH:
                self.xml["EnableEnhancedInstructionSet"] = ARCH[word]
            elif word.startswith("/FI"):
                self.xml["ForcedIncludeFiles"] = macro(word[3:]) + ";%(ForcedIncludeFiles)"
            elif word == "/permissive-":
                self.xml["ConformanceMode"] = "true"
            elif word.lower() in ("/bigobj", "-bigobj"):
                self.xml["BigObj"] = "true"
            elif word == "-openmp":
                self.xml["OpenMPSupport"] = "true"
            elif word in ("/utf-8", "/Zc:lambda", "/experimental:c11atomics"):
                self.options.append(word)
            elif not known.match(word):
                raise SystemExit(f"unknown option {word}")
            if word == "/external:anglebrackets":
                self.xml["TreatAngleIncludeAsExternal"] = "true"

    def all(self):
        result = dict(self.xml)
        result["PreprocessorDefinitions"] = ";".join(self.defines + ["%(PreprocessorDefinitions)"])
        result["AdditionalIncludeDirectories"] = ";".join(self.includes + ["%(AdditionalIncludeDirectories)"])
        options = self.options + [f'/external:I "{p}"' for p in self.system]
        if options:
            result["AdditionalOptions"] = " ".join(options + ["%(AdditionalOptions)"])
        return {k: v for k, v in result.items() if not v.startswith("%(")}


class Project:
    def __init__(self, model, name):
        target = model.targets[name]
        self.name = name
        self.kind = KINDS[target["type"]]
        self.plugin = name[6:] if target["type"] == "MODULE_LIBRARY" else None
        self.gpl, self.files = model.plugins[self.plugin] if self.plugin else (False, [])
        sources = [model.path(s["path"]) for s in target["sources"]]
        self.resources = [s for s in sources if s.endswith(".rc")]
        self.compiled = []  # path, settings
        for group in target.get("compileGroups", []):
            if group["language"] != "RC":
                settings = Settings(model, group)
                self.compiled += [(sources[i], settings) for i in group["sourceIndexes"]]
        self.compiled.sort(key=lambda c: c[0].lower())
        self.headers = []
        if name == "XvSignal":
            self.headers = sorted((p.relative_to(ROOT).as_posix() for d in ("include/XvSignal", "src") for p in (ROOT / d).rglob("*.h*")), key=str.lower)
        self.references, self.libraries = [], []
        for dependency in target.get("dependencies", []):
            other = model.names[dependency["id"]]
            if self.kind != "StaticLibrary" and model.targets[other]["type"] in KINDS:
                self.references.append(other)
        self.references.sort(key=str.lower)
        for fragment in target.get("link", {}).get("commandFragments", []):
            if fragment["role"] != "libraries" or fragment["fragment"].startswith("kernel32.lib "):
                continue
            for library in fragment["fragment"].split() if "deps" not in fragment["fragment"] else [fragment["fragment"].strip('"')]:
                if re.search(r"(^|\\)Release\\\w+\.lib$", library, re.I) and "deps\\" not in library:
                    continue  # another project
                library = macro(model.path(library)) if "\\" in library or "/" in library else library
                if library not in self.libraries:
                    self.libraries.append(library)
        # One file of every library that has to be there
        self.needs = []
        used = [p for p, _ in self.compiled] + self.files + [m for _, s in self.compiled for m in s.includes + s.system] + self.libraries
        used = [u.replace("$(XvLibraries)", VCPKG).replace("$(XvRoot)", "").replace("\\", "/") for u in used]
        for used_path in used:
            place = VCPKG if used_path.startswith(VCPKG) else "/".join(used_path.split("/")[:2])
            if used_path.startswith("deps/") and not any(n.startswith(place) for n in self.needs):
                libraries = [u for u in used if u.startswith(place) and u.endswith(".lib")]
                self.needs.append(libraries[0] if libraries else used_path)

    def folder(self):
        if self.plugin:
            return "Plugins under the GPL, only built on request" if self.gpl else "Plugins"
        if self.name.startswith("xvlib_"):
            return "Libraries of the plugins"
        if self.name.startswith("xvsig_"):
            return "Libraries of XvSignal"
        return "Tests" if self.name.startswith("test_") else "Examples" if self.name.startswith("example_") else None

    def xml(self):
        out = []
        add = out.append
        add('<?xml version="1.0" encoding="utf-8"?>')
        add("<!-- Written by scripts/make_vs_projects.py -->")
        add('<Project DefaultTargets="Build" xmlns="http://schemas.microsoft.com/developer/msbuild/2003">')
        add('  <ItemGroup Label="ProjectConfigurations">')
        for configuration in ("Debug", "Release"):
            add(f'    <ProjectConfiguration Include="{configuration}|x64">\n      <Configuration>{configuration}</Configuration>\n      <Platform>x64</Platform>\n    </ProjectConfiguration>')
        add("  </ItemGroup>")
        add('  <PropertyGroup Label="Globals">\n    <VCProjectVersion>17.0</VCProjectVersion>\n    <Keyword>Win32Proj</Keyword>')
        add(f"    <ProjectGuid>{guid(self.name)}</ProjectGuid>\n    <RootNamespace>{self.name}</RootNamespace>\n    <WindowsTargetPlatformVersion>10.0</WindowsTargetPlatformVersion>")
        kind = "Plugin" if self.plugin else "Library" if self.kind == "StaticLibrary" else "Program" if self.kind == "Application" else "Core"
        add(f"    <XvKind>{kind}</XvKind>")
        for need in self.needs:
            add(f"    <XvMissing Condition=\"!Exists('{item(need)}')\">true</XvMissing>")
        add("  </PropertyGroup>")
        add('  <Import Project="$(VCTargetsPath)\\Microsoft.Cpp.Default.props" />')
        add("  <!-- The toolset of the Visual Studio that opens the project: v143 in 2022, v145 in 2026 -->")
        add(f'  <PropertyGroup Label="Configuration">\n    <ConfigurationType>{self.kind}</ConfigurationType>')
        if self.needs:
            add("    <ConfigurationType Condition=\"'$(XvMissing)'=='true'\">Utility</ConfigurationType>")
        add("    <PlatformToolset>$(DefaultPlatformToolset)</PlatformToolset>\n    <CharacterSet>MultiByte</CharacterSet>\n    <UseDebugLibraries>false</UseDebugLibraries>\n  </PropertyGroup>")
        add('  <Import Project="$(VCTargetsPath)\\Microsoft.Cpp.props" />\n  <ImportGroup Label="PropertySheets">')
        add("    <Import Project=\"$(UserRootDir)\\Microsoft.Cpp.$(Platform).user.props\" Condition=\"exists('$(UserRootDir)\\Microsoft.Cpp.$(Platform).user.props')\" Label=\"LocalAppDataPlatform\" />")
        add('    <Import Project="XvSignal.props" />\n  </ImportGroup>')
        common = Counter(id(s) for _, s in self.compiled).most_common(1)[0][0]
        common = next(s for _, s in self.compiled if id(s) == common).all()
        for _, settings in self.compiled:  # C and C++ in one project
            for key in ("LanguageStandard", "LanguageStandard_C"):
                if key in settings.xml:
                    common.setdefault(key, settings.xml[key])
        add("  <ItemDefinitionGroup>\n    <ClCompile>")
        for key, value in common.items():
            add(f"      <{key}>{escape(value)}</{key}>")
        add("    </ClCompile>")
        if self.kind != "StaticLibrary":
            add(f"    <Link>\n      <SubSystem>{'Console' if self.kind == 'Application' else 'Windows'}</SubSystem>")
            if self.libraries:
                add(f"      <AdditionalDependencies>{escape(';'.join(self.libraries))};%(AdditionalDependencies)</AdditionalDependencies>")
            add("    </Link>")
        add("  </ItemDefinitionGroup>")
        if self.headers:
            add("  <ItemGroup>")
            out.extend(f'    <ClInclude Include="{item(h)}" />' for h in self.headers)
            add("  </ItemGroup>")
        add("  <ItemGroup>")
        same = Counter(PurePosixPath(p).stem.lower() for p, _ in self.compiled)
        for path, settings in self.compiled:
            own = settings.all()
            extra = {k: v for k, v in own.items() if common.get(k) != v}
            for key in common:
                if key not in own and not key.startswith("LanguageStandard"):
                    extra[key] = ""
            if same[PurePosixPath(path).stem.lower()] > 1:  # their results must not overwrite each other
                extra["ObjectFileName"] = "$(IntDir)" + "\\".join(PurePosixPath(path).parts[-3:-1]) + "\\"
            if extra:
                add(f'    <ClCompile Include="{item(path)}">')
                out.extend(f"      <{k}>{escape(v)}</{k}>" for k, v in extra.items())
                add("    </ClCompile>")
            else:
                add(f'    <ClCompile Include="{item(path)}" />')
        add("  </ItemGroup>")
        if self.resources:
            add('  <ItemGroup>\n    <ResourceCompile Include="XvSignal.rc" />\n  </ItemGroup>')
        if self.files:
            add("  <ItemGroup>")
            for path in self.files:
                add(f"    <CopyFileToFolders Include=\"{item(path)}\" Condition=\"Exists('{item(path)}')\">\n      <DestinationFolders>$(OutDir)</DestinationFolders>\n    </CopyFileToFolders>")
            add("  </ItemGroup>")
        if self.references:
            add("  <ItemGroup>")
            for other in self.references:
                add(f'    <ProjectReference Include="{other}.vcxproj">\n      <Project>{guid(other)}</Project>\n    </ProjectReference>')
            add("  </ItemGroup>")
        add('  <Import Project="$(VCTargetsPath)\\Microsoft.Cpp.targets" />\n  <Import Project="XvSignal.targets" />\n</Project>')
        return "\n".join(out) + "\n"

    def filters(self):
        """The folders in the Solution Explorer"""
        files = [("ClInclude", h) for h in self.headers] + [("ClCompile", p) for p, _ in self.compiled]
        if len(files) < 12:
            return None
        base = os.path.commonpath([str(PurePosixPath(p).parent) for _, p in files]).replace("\\", "/")
        folder = {p: str(PurePosixPath(p).parent)[len(base):].strip("/").replace("/", "\\") for _, p in files}
        names = {str(PurePosixPath(f.replace("\\", "/"))).replace("/", "\\") for f in folder.values() if f}
        names |= {"\\".join(n.split("\\")[:i]) for n in names for i in range(1, n.count("\\") + 1)}
        out = ['<?xml version="1.0" encoding="utf-8"?>', '<Project ToolsVersion="4.0" xmlns="http://schemas.microsoft.com/developer/msbuild/2003">', "  <ItemGroup>"]
        out += [f'    <Filter Include="{n}">\n      <UniqueIdentifier>{guid(self.name + "/" + n).lower()}</UniqueIdentifier>\n    </Filter>' for n in sorted(names)]
        out += ["  </ItemGroup>", "  <ItemGroup>"]
        for kind, path in files:
            out.append(f'    <{kind} Include="{item(path)}">\n      <Filter>{folder[path]}</Filter>\n    </{kind}>' if folder[path] else f'    <{kind} Include="{item(path)}" />')
        return "\n".join(out + ["  </ItemGroup>", "</Project>"]) + "\n"


# ---- solutions -------------------------------------------------------------------------------------

def solution(year, projects):
    major, version = SOLUTIONS[year]
    order = {None: 0, "Examples": 1, "Libraries of XvSignal": 2, "Plugins": 3, "Libraries of the plugins": 4, "Plugins under the GPL, only built on request": 5, "Tests": 6}
    projects = sorted(projects, key=lambda p: (order[p.folder()], p.name != "XvSignalTool", p.name.lower()))  # the first one is what F5 starts
    used_by_free = {r for p in projects if not p.gpl for r in p.references}
    out = ["", "Microsoft Visual Studio Solution File, Format Version 12.00", f"# Visual Studio Version {major}", f"VisualStudioVersion = {version}", "MinimumVisualStudioVersion = 17.0.31903.59"]
    for p in projects:
        out += [f'Project("{{8BC9CEB8-8B4A-11D0-8D11-00A0C91BC942}}") = "{p.name}", "vs\\{p.name}.vcxproj", "{guid(p.name)}"', "EndProject"]
    folders = [f for f in order if f]
    for f in folders:
        out += [f'Project("{{2150E333-8FDC-42A3-9474-1A3956D46DE8}}") = "{f}", "{f}", "{guid("folder " + f)}"', "EndProject"]
    out += [f'Project("{{2150E333-8FDC-42A3-9474-1A3956D46DE8}}") = "Settings", "Settings", "{guid("folder Settings")}"', "\tProjectSection(SolutionItems) = preProject"]
    out += [f"\t\t{f} = {f}" for f in ("README.md", "vs\\XvSignal.props", "vs\\XvSignal.targets")] + ["\tEndProjectSection", "EndProject", "Global"]
    out += ["\tGlobalSection(SolutionConfigurationPlatforms) = preSolution", "\t\tDebug|x64 = Debug|x64", "\t\tRelease|x64 = Release|x64", "\tEndGlobalSection"]
    out.append("\tGlobalSection(ProjectConfigurationPlatforms) = postSolution")
    for p in projects:
        built = not p.gpl and (not p.name.startswith("xvlib_") or p.name in used_by_free)
        for c in ("Debug", "Release"):
            out.append(f"\t\t{guid(p.name)}.{c}|x64.ActiveCfg = {c}|x64")
            if built:
                out.append(f"\t\t{guid(p.name)}.{c}|x64.Build.0 = {c}|x64")
    out += ["\tEndGlobalSection", "\tGlobalSection(SolutionProperties) = preSolution", "\t\tHideSolutionNode = FALSE", "\tEndGlobalSection", "\tGlobalSection(NestedProjects) = preSolution"]
    out += [f"\t\t{guid(p.name)} = {guid('folder ' + p.folder())}" for p in projects if p.folder()]
    return "\n".join(out + ["\tEndGlobalSection", "EndGlobal", ""])


# ---- all of it -------------------------------------------------------------------------------------

def version():
    return re.search(r"project\(XvSignal VERSION ([0-9.]+)", (ROOT / "CMakeLists.txt").read_text())[1]


def write(path, text):
    path.write_bytes(b"\xef\xbb\xbf" + text.replace("\n", "\r\n").encode())


def make():
    model = Model()
    expected = {p.stem for p in (ROOT / "plugins/src").glob("*.cpp")} - ELSEWHERE
    if missing := expected - model.plugins.keys():
        raise SystemExit("CMake did not find the libraries for: " + " ".join(sorted(missing)) + "\nRun scripts\\get_libraries.ps1, and in plugins/third_party/znedi3: git submodule update --init graphengine")
    projects = [Project(model, n) for n, t in model.targets.items() if t["type"] in KINDS]
    needs = {p.name: p.needs for p in projects}
    for p in projects:  # a plugin needs what its library needs
        for other in p.references:
            p.needs = p.needs + [n for n in needs[other] if n not in p.needs]
    VS.mkdir(exist_ok=True)
    for old in list(VS.glob("*.vcxproj")) + list(VS.glob("*.vcxproj.filters")):
        old.unlink()
    for p in projects:
        write(VS / f"{p.name}.vcxproj", p.xml())
        if filters := p.filters():
            write(VS / f"{p.name}.vcxproj.filters", filters)
    for year in SOLUTIONS:
        write(ROOT / f"XvSignal_vs{year}.sln", solution(year, projects))
    numbers = version().split(".")
    resource = (ROOT / "cmake/XvSignal.rc.in").read_text().replace("@PROJECT_VERSION@", version())
    for name, number in zip(("MAJOR", "MINOR", "PATCH"), numbers):
        resource = resource.replace(f"@PROJECT_VERSION_{name}@", number)
    (VS / "XvSignal.rc").write_bytes(resource.replace("\n", "\r\n").encode())
    print(f"{len(projects)} projects, {sum(1 for p in projects if p.plugin)} of them plugins")


def check():
    problems, named = [], set()
    for project in sorted(VS.glob("*.vcxproj")):
        for path in re.findall(r'<Cl(?:Compile|Include) Include="\.\.\\([^"]+)"', project.read_text(encoding="utf-8-sig")):
            path = path.replace("\\", "/")
            named.add(path)
            nested = path.startswith("plugins/third_party/znedi3/graphengine/")  # not fetched by everybody
            if not path.startswith("deps/") and not nested and not (ROOT / path).exists():
                problems.append(f"{project.name}: {path} does not exist")
    own = [p for d, pattern in (("src", "**/*.cpp"), ("src", "**/*.h"), ("include", "**/*.h*"), ("tests", "*.c*"), ("tools", "*.cpp"), ("examples", "*.c*"), ("plugins/src", "*.cpp")) for p in (ROOT / d).glob(pattern)]
    for path in own:
        name = path.relative_to(ROOT).as_posix()
        if name not in named and path.stem not in ELSEWHERE:
            problems.append(f"{name} is in no project")
    if f'"{version()}"' not in (VS / "XvSignal.rc").read_text():
        problems.append("vs/XvSignal.rc has another version than CMakeLists.txt")
    for problem in problems:
        print(problem)
    print("Run scripts/make_vs_projects.py" if problems else f"{len(named)} files in {len(list(VS.glob('*.vcxproj')))} projects: ok")
    return 1 if problems else 0


if __name__ == "__main__":
    if sys.argv[1:] == ["--check"]:
        sys.exit(check())
    if sys.platform == "win32":
        run_cmake()
    elif not BUILD.exists():
        sys.exit(__doc__)
    make()
