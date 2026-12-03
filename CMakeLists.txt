cmake_minimum_required(VERSION 3.20)
project(rdr2max VERSION 1.5.19 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Code that does not depend on Windows. Unit tested on any OS (see tests/).
add_library(rdr2max_core STATIC
	src/pattern.cpp
	src/settings_xml.cpp
	src/ngx_params.cpp
	src/pe_exports.cpp
	src/rtss_cfg.cpp
	src/status.cpp
	src/portable_file.cpp
	src/save_library.cpp
	src/save_slots.cpp
	src/thumbnail.cpp
	src/hdr_mode.cpp
	src/ccd_pick.cpp
	src/cloth_patch.cpp
	src/hunting_rules.cpp
	src/intro_skip_rules.cpp)
target_include_directories(rdr2max_core PUBLIC src)

if(WIN32)
	# The add-on itself: a DLL with the .addon64 extension ReShade looks for.
	enable_language(RC)
	add_library(rdr2max_addon SHARED
		src/version.rc
		src/addon_main.cpp
		src/fullscreen.cpp
		src/letterbox.cpp
		src/code_scan.cpp
		src/code_patch.cpp
		src/cloth_rate.cpp
		src/intro_skip.cpp
		src/settings_enforcer.cpp
		src/live_quality.cpp
		src/live_quality_game.cpp
		src/ngx_hook.cpp
		src/rockstar_overlay.cpp
		src/nvidia_drs.cpp
		src/rtss_profile.cpp
		src/system_profiles.cpp
		src/file_guard.cpp
		src/mod_backup.cpp
		src/win_util.cpp
		src/script_hook.cpp
		src/perfect_hunting.cpp
		src/quick_save.cpp
		src/quick_save_ui.cpp
		src/windows_hdr.cpp
		src/renodx_live.cpp
		src/display_hdr.cpp
		src/cpu_affinity.cpp)
	target_include_directories(rdr2max_addon PRIVATE src third_party/reshade/include third_party/imgui)
	# The version lives only in project() above; the code and the version
	# resource (src/version.rc) both get it from these definitions.
	target_compile_definitions(rdr2max_addon PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _WIN32_WINNT=0x0A00
		RDR2MAX_VERSION="${PROJECT_VERSION}"
		RDR2MAX_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
		RDR2MAX_VERSION_MINOR=${PROJECT_VERSION_MINOR}
		RDR2MAX_VERSION_PATCH=${PROJECT_VERSION_PATCH})
	target_link_libraries(rdr2max_addon PRIVATE rdr2max_core user32 shell32 ole32 advapi32 version)
	set_target_properties(rdr2max_addon PROPERTIES PREFIX "" OUTPUT_NAME "RDR2Max" SUFFIX ".addon64")

	# RDR2MaxSetup.exe: the helper the add-on starts (as administrator) to write
	# the NVIDIA and RTSS profiles. Shares their code with the add-on.
	add_executable(rdr2max_setup WIN32
		tools/setup_main.cpp
		tools/setup.rc
		src/nvidia_drs.cpp
		src/rtss_profile.cpp
		src/win_util.cpp)
	target_include_directories(rdr2max_setup PRIVATE src)
	target_compile_definitions(rdr2max_setup PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _WIN32_WINNT=0x0A00
		RDR2MAX_VERSION="${PROJECT_VERSION}"
		RDR2MAX_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
		RDR2MAX_VERSION_MINOR=${PROJECT_VERSION_MINOR}
		RDR2MAX_VERSION_PATCH=${PROJECT_VERSION_PATCH})
	target_link_libraries(rdr2max_setup PRIVATE rdr2max_core shell32 ole32 advapi32 version)
	set_target_properties(rdr2max_setup PROPERTIES OUTPUT_NAME "RDR2MaxSetup")

	# RDR2MaxGuard.exe: the Steam launch wrapper that restores purged mod
	# files before the game starts (src/file_guard.hpp).
	add_executable(rdr2max_guard WIN32
		tools/guard_main.cpp
		tools/guard.rc
		src/file_guard.cpp
		src/win_util.cpp)
	target_include_directories(rdr2max_guard PRIVATE src)
	target_compile_definitions(rdr2max_guard PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE _WIN32_WINNT=0x0A00
		RDR2MAX_VERSION="${PROJECT_VERSION}"
		RDR2MAX_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
		RDR2MAX_VERSION_MINOR=${PROJECT_VERSION_MINOR}
		RDR2MAX_VERSION_PATCH=${PROJECT_VERSION_PATCH})
	target_link_libraries(rdr2max_guard PRIVATE shell32 ole32 version)
	set_target_properties(rdr2max_guard PROPERTIES OUTPUT_NAME "RDR2MaxGuard")

	add_library(rdr2max_portable SHARED tools/portable_reshade.cpp)
	set_target_properties(rdr2max_portable PROPERTIES PREFIX "" OUTPUT_NAME "RDR2MaxPortable" SUFFIX ".asi")
	if(MINGW)
		target_link_options(rdr2max_portable PRIVATE -static -static-libgcc -static-libstdc++)
	endif()

	# RDR2MaxScriptHook.asi: an empty ASI plugin that imports Script Hook RDR2,
	# so the ASI loader makes the game load ScriptHookRDR2.dll at startup
	# (tools/scripthook_asi.cpp explains why). Needs MinGW's dlltool (GNU or
	# LLVM) to make the import library from tools/scripthook_rdr2.def.
	if(MINGW)
		get_filename_component(RDR2MAX_CXX_DIR "${CMAKE_CXX_COMPILER}" DIRECTORY)
		string(REGEX REPLACE "g\\+\\+(-posix)?(\\.exe)?$" "" RDR2MAX_TOOL_PREFIX "${CMAKE_CXX_COMPILER}")
		get_filename_component(RDR2MAX_TOOL_PREFIX "${RDR2MAX_TOOL_PREFIX}" NAME)
		find_program(RDR2MAX_DLLTOOL NAMES ${RDR2MAX_TOOL_PREFIX}dlltool dlltool llvm-dlltool HINTS "${RDR2MAX_CXX_DIR}" REQUIRED)
		set(RDR2MAX_SH_IMPLIB "${CMAKE_CURRENT_BINARY_DIR}/libscripthook_rdr2.a")
		add_custom_command(OUTPUT "${RDR2MAX_SH_IMPLIB}"
			COMMAND "${RDR2MAX_DLLTOOL}" -m i386:x86-64 -d "${CMAKE_CURRENT_SOURCE_DIR}/tools/scripthook_rdr2.def" -l "${RDR2MAX_SH_IMPLIB}"
			DEPENDS tools/scripthook_rdr2.def
			COMMENT "Import library for ScriptHookRDR2.dll")
		add_custom_target(rdr2max_scripthook_implib DEPENDS "${RDR2MAX_SH_IMPLIB}")
		add_library(rdr2max_scripthook_asi SHARED tools/scripthook_asi.cpp)
		add_dependencies(rdr2max_scripthook_asi rdr2max_scripthook_implib)
		target_compile_definitions(rdr2max_scripthook_asi PRIVATE WIN32_LEAN_AND_MEAN)
		target_link_libraries(rdr2max_scripthook_asi PRIVATE "${RDR2MAX_SH_IMPLIB}")
		target_link_options(rdr2max_scripthook_asi PRIVATE -static -static-libgcc -static-libstdc++)
		target_compile_options(rdr2max_scripthook_asi PRIVATE -Wall -Wextra -Wno-unused-parameter)
		set_target_properties(rdr2max_scripthook_asi PROPERTIES PREFIX "" OUTPUT_NAME "RDR2MaxScriptHook" SUFFIX ".asi")
	endif()

	if(MINGW)
		target_link_options(rdr2max_guard PRIVATE -static -static-libgcc -static-libstdc++ -municode)
		target_compile_options(rdr2max_guard PRIVATE -Wall -Wextra -Wno-unused-parameter)
		target_link_options(rdr2max_setup PRIVATE -static -static-libgcc -static-libstdc++ -municode)
		target_compile_options(rdr2max_setup PRIVATE -Wall -Wextra -Wno-unused-parameter)
		if(CMAKE_HOST_UNIX)
			target_include_directories(rdr2max_addon PRIVATE cmake/mingw-compat)
		endif()
		# No MinGW runtime DLLs next to the game: link the C++ runtime statically.
		target_link_options(rdr2max_addon PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--exclude-all-symbols)
		target_compile_options(rdr2max_addon PRIVATE -Wall -Wextra -Wno-unused-parameter)
		target_compile_options(rdr2max_core PRIVATE -Wall -Wextra)
		# Release: drop code nothing calls and the debug/symbol tables, so the
		# game loads and maps less (1.5.10). Exceptions use the .pdata/.xdata
		# unwind tables, which the linker always keeps, never the DWARF data.
		set(RDR2MAX_LEAN_LINKED rdr2max_portable rdr2max_addon rdr2max_setup rdr2max_guard)
		if(TARGET rdr2max_scripthook_asi)
			list(APPEND RDR2MAX_LEAN_LINKED rdr2max_scripthook_asi)
		endif()
		foreach(lean_target rdr2max_core ${RDR2MAX_LEAN_LINKED})
			target_compile_options(${lean_target} PRIVATE "$<$<CONFIG:Release>:-ffunction-sections;-fdata-sections>")
		endforeach()
		foreach(lean_target ${RDR2MAX_LEAN_LINKED})
			target_link_options(${lean_target} PRIVATE "$<$<CONFIG:Release>:-Wl,--gc-sections;-s>")
		endforeach()
	elseif(MSVC)
		target_compile_options(rdr2max_addon PRIVATE /W4 /permissive- /utf-8)
		target_compile_options(rdr2max_setup rdr2max_guard PRIVATE /W4 /permissive- /utf-8)
		target_link_options(rdr2max_setup PRIVATE /MANIFEST:NO)
		set_property(TARGET rdr2max_addon rdr2max_core rdr2max_setup rdr2max_guard PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
	endif()
else()
	enable_testing()
	add_executable(rdr2max_tests tests/test_main.cpp)
	target_link_libraries(rdr2max_tests PRIVATE rdr2max_core)
	target_compile_options(rdr2max_tests PRIVATE -Wall -Wextra)
	target_compile_options(rdr2max_core PRIVATE -Wall -Wextra)
	add_test(NAME unit COMMAND rdr2max_tests ${CMAKE_CURRENT_SOURCE_DIR}/tests/data)
endif()
