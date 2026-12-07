# fz_audio: portable one-shot mixer and built-in samples. No ESP-IDF and no LVGL.
# One file serves the ESP-IDF component build and the host build in ../../host.

if(CMAKE_SCRIPT_MODE_FILE)
  idf_component_register(REQUIRES fz_core)
  return()
endif()

file(GLOB FZ_AUDIO_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/src/*.cpp")

# Embed design/sounds/pcm/*.s16le as int16 arrays (same rate as /audio).
get_filename_component(FZ_SOUNDS_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../../design/sounds" ABSOLUTE)
set(FZ_SOUNDS_EMBED_CPP "${CMAKE_CURRENT_BINARY_DIR}/sounds_embedded.cpp")
set(FZ_SOUND_IDS tick listen soft chime alarm)
set(FZ_EMBED_PY "${CMAKE_CURRENT_BINARY_DIR}/embed_sounds.py")
file(WRITE "${FZ_EMBED_PY}" [=[
import pathlib, struct, sys
out_path = pathlib.Path(sys.argv[1])
sounds_dir = pathlib.Path(sys.argv[2])
ids = sys.argv[3:]
lines = [
    "// Generated from design/sounds/pcm/*.s16le. Do not edit.\n",
    "#include <cstdint>\n",
    "extern \"C\" {\n",
]
for name in ids:
    raw = (sounds_dir / "pcm" / f"{name}.s16le").read_bytes()
    if len(raw) % 2:
        raise SystemExit(f"{name}: odd byte length")
    frames = len(raw) // 2
    samples = struct.unpack("<" + "h" * frames, raw)
    lines.append(f"extern const unsigned fz_sound_{name}_frames = {frames};\n")
    lines.append(f"extern const std::int16_t fz_sound_{name}_pcm[{frames}] = {{\n")
    row = []
    for i, s in enumerate(samples):
        row.append(str(s))
        if len(row) == 16 or i + 1 == frames:
            lines.append("  " + ", ".join(row) + ",\n")
            row = []
    lines.append("};\n")
lines.append("}\n")
text = "".join(lines)
tmp = out_path.with_suffix(out_path.suffix + ".tmp")
tmp.write_text(text)
if not out_path.exists() or out_path.read_text() != text:
    tmp.replace(out_path)
else:
    tmp.unlink(missing_ok=True)
]=])

set(FZ_PCM_FILES "")
foreach(id ${FZ_SOUND_IDS})
  list(APPEND FZ_PCM_FILES "${FZ_SOUNDS_DIR}/pcm/${id}.s16le")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FZ_SOUNDS_DIR}/pcm/${id}.s16le")
endforeach()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FZ_SOUNDS_DIR}/sounds.json")

find_package(Python3 COMPONENTS Interpreter REQUIRED)
execute_process(
  COMMAND "${Python3_EXECUTABLE}" "${FZ_EMBED_PY}" "${FZ_SOUNDS_EMBED_CPP}" "${FZ_SOUNDS_DIR}" ${FZ_SOUND_IDS}
  RESULT_VARIABLE FZ_EMBED_RC
)
if(NOT FZ_EMBED_RC EQUAL 0)
  message(FATAL_ERROR "fz_audio: failed to embed design/sounds/pcm")
endif()

if(ESP_PLATFORM)
  idf_component_register(SRCS ${FZ_AUDIO_SOURCES} "${FZ_SOUNDS_EMBED_CPP}" INCLUDE_DIRS "include"
                         REQUIRES fz_core)
else()
  add_library(fz_audio STATIC ${FZ_AUDIO_SOURCES} "${FZ_SOUNDS_EMBED_CPP}")
  target_include_directories(fz_audio PUBLIC "${CMAKE_CURRENT_LIST_DIR}/include")
  target_compile_features(fz_audio PUBLIC cxx_std_17)
  target_link_libraries(fz_audio PUBLIC fz_core)
endif()
