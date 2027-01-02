from conan import ConanFile
from conan.tools.files import copy
from conan.tools.cmake import CMakeToolchain
from os import path


class Chatterino(ConanFile):
    name = "Chatterino"
    requires = "boost/1.93.0", "hunspell/1.7.5", "openssl/3.6.5"
    settings = "os", "compiler", "build_type", "arch"
    default_options = {
        "with_benchmark": False,
        "openssl*:shared": True,
        "hunspell*:shared": False,
        # Keep this in sync with the `without_*` options from https://conan.io/center/recipes/boost
        "boost*:without_atomic": True,
        "boost*:without_charconv": False,
        "boost*:without_chrono": True,
        "boost*:without_cobalt": True,
        "boost*:without_context": True,
        "boost*:without_contract": True,
        "boost*:without_coroutine": True,
        "boost*:without_date_time": True,
        "boost*:without_exception": True,
        "boost*:without_fiber": True,
        "boost*:without_filesystem": True,
        "boost*:without_graph": True,
        "boost*:without_graph_parallel": True,
        "boost*:without_iostreams": True,
        "boost*:without_json": False,
        "boost*:without_locale": True,
        "boost*:without_log": True,
        "boost*:without_math": True,
        "boost*:without_mpi": True,
        "boost*:without_nowide": True,
        "boost*:without_process": True,
        "boost*:without_program_options": True,
        "boost*:without_python": True,
        "boost*:without_random": True,
        "boost*:without_regex": True,
        "boost*:without_serialization": True,
        "boost*:without_stacktrace": True,
        "boost*:without_test": True,
        "boost*:without_thread": True,
        "boost*:without_timer": True,
        "boost*:without_type_erasure": True,
        "boost*:without_url": True,
        "boost*:without_wave": True,
        # Video backgrounds of themes (only with with_theme_video=True).
        # FFmpeg is only used as a separate program to convert chosen videos,
        # built without GPL or nonfree parts (LGPL 2.1 or later).
        "with_theme_video": False,
        "libwebm/*:with_new_parser_api": True,
        "libwebm/*:with_pes_ts": False,
        "ffmpeg/*:shared": False,
        "ffmpeg/*:avdevice": False,
        "ffmpeg/*:swresample": False,
        "ffmpeg/*:postproc": False,
        "ffmpeg/*:disable_everything": True,
        "ffmpeg/*:enable_decoders": "h264,hevc,vp8,vp9,libdav1d,mpeg4,mjpeg,png,gif,webp",
        "ffmpeg/*:enable_encoders": "libvpx_vp8",
        "ffmpeg/*:enable_demuxers": "mov,matroska,avi,gif,image2,webp_anim",
        "ffmpeg/*:enable_muxers": "webm",
        "ffmpeg/*:enable_parsers": "h264,hevc,vp8,vp9,av1,mpeg4video,mjpeg,png,gif,webp",
        "ffmpeg/*:enable_protocols": "file,pipe",
        "ffmpeg/*:enable_filters": "scale,fps,setpts,setsar,format,transpose,hflip,vflip",
        "ffmpeg/*:with_programs": True,
        "ffmpeg/*:with_bzip2": False,
        "ffmpeg/*:with_lzma": False,
        "ffmpeg/*:with_libiconv": False,
        "ffmpeg/*:with_freetype": False,
        "ffmpeg/*:with_openjpeg": False,
        "ffmpeg/*:with_openh264": False,
        "ffmpeg/*:with_opus": False,
        "ffmpeg/*:with_vorbis": False,
        "ffmpeg/*:with_libx264": False,
        "ffmpeg/*:with_libx265": False,
        "ffmpeg/*:with_libmp3lame": False,
        "ffmpeg/*:with_libfdk_aac": False,
        "ffmpeg/*:with_libwebp": False,
        "ffmpeg/*:with_ssl": False,
        "ffmpeg/*:with_libalsa": False,
        "ffmpeg/*:with_pulse": False,
        "ffmpeg/*:with_vaapi": False,
        "ffmpeg/*:with_vdpau": False,
        "ffmpeg/*:with_xcb": False,
        "ffmpeg/*:with_xlib": False,
        "ffmpeg/*:with_appkit": False,
        "ffmpeg/*:with_avfoundation": False,
        "ffmpeg/*:with_coreimage": False,
        "ffmpeg/*:with_audiotoolbox": False,
        "ffmpeg/*:with_videotoolbox": False,
        "ffmpeg/*:with_libsvtav1": False,
        "ffmpeg/*:with_libaom": False,
        "ffmpeg/*:with_libdav1d": True,
    }
    options = {
        "with_benchmark": [True, False],
        # Video backgrounds of themes: libvpx, libwebm and libyuv to play
        # them, and the ffmpeg programs to convert chosen videos.
        "with_theme_video": [True, False],
    }
    generators = "CMakeDeps"

    def requirements(self):
        if self.settings.os == "Windows":
            self.requires("libavif/1.4.1")
        if self.options.get_safe("with_benchmark", False):
            self.requires("benchmark/1.9.0")

        if self.options.get_safe("with_theme_video", False):
            self.requires("libvpx/1.16.0", force=True)
            self.requires("libwebm/1.0.0.32")
            self.requires("libyuv/1892")
            self.requires("ffmpeg/7.1.5")

    def generate(self):
        tc = CMakeToolchain(self)
        # FIXME: Not sure about macOS here.
        if self.settings.os == "Windows":
            tc.blocks.remove("compilers")
            tc.blocks.remove("cmake_flags_init")
            tc.blocks.remove("cppstd")
            tc.blocks.remove("libcxx")
            tc.blocks.remove("generic_system")
            tc.blocks.remove("user_toolchain")
            tc.blocks.remove("output_dirs")
            tc.blocks.remove("apple_system")
        tc.user_presets_path = False
        tc.generate()

        if self.options.get_safe("with_theme_video", False):
            # The converter programs and the licenses of everything in them go
            # next to the program.
            media = self.dependencies["ffmpeg"]
            for destination in ("bin/support/media", "Chatterino2/support/media"):
                media_directory = path.join(self.build_folder, destination)
                for program in ("ffmpeg", "ffprobe"):
                    filename = program + (
                        ".exe" if self.settings.os == "Windows" else ""
                    )
                    copy(
                        self,
                        filename,
                        media.cpp_info.bindirs[0],
                        media_directory,
                        keep_path=False,
                    )

                for package in ("ffmpeg", "libvpx", "libwebm", "libyuv", "dav1d", "zlib"):
                    if package not in self.dependencies:
                        continue
                    dependency = self.dependencies[package]
                    copy(
                        self,
                        "*",
                        path.join(dependency.package_folder, "licenses"),
                        path.join(media_directory, "licenses", package),
                    )

                copy(
                    self,
                    "ffmpeg-*",
                    path.join(self.recipe_folder, "resources", "licenses"),
                    path.join(media_directory, "licenses", "ffmpeg"),
                )

        def copy_bin(dep, selector, subdir):
            src = path.realpath(dep.cpp_info.bindirs[0])
            dst = path.realpath(path.join(self.build_folder, subdir))

            if src == dst:
                return

            copy(self, selector, src, dst, keep_path=False)

        for dep in self.dependencies.values():
            # macOS
            copy_bin(dep, "*.dylib", "bin")
            # Windows
            copy_bin(dep, "*.dll", "bin")
            copy_bin(dep, "*.dll", "Chatterino2")  # used in CI
            # Linux
            libdirs = dep.cpp_info.libdirs
            if len(libdirs) > 0:
                copy(
                    self,
                    "*.so*",
                    libdirs[0],
                    path.join(self.build_folder, "bin"),
                    keep_path=False,
                )
