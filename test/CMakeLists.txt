# fmgen-fix の試験の道具。使い方は README.md

cmake_minimum_required(VERSION 3.20)
project(FmgenFixTest LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(FMGEN_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src" CACHE PATH "試験する fmgen の src")
set(NUKED_OPM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../NukedEngine/cores/opm" CACHE PATH "比べる相手の Nuked-OPM (opm.c と opm.h)")
set(NUKED_OPN2_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../NukedEngine/cores/opn2" CACHE PATH "比べる相手の Nuked-OPN2 (ym3438.c と ym3438.h)")
set(NUKED_OPNB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Nuked-OPNB" CACHE PATH "比べる相手の Nuked-OPNB (opnb.c と opnb.h)")
set(OPZ_LLE_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/../../YM2414-LLE" CACHE PATH "比べる相手の YM2414-LLE (opz_lle.c と opz_lle.h)")
set(YMFM_SRC_DIR   "${CMAKE_CURRENT_SOURCE_DIR}/../../ymfm-fix/src" CACHE PATH "比べる相手の ymfm-fix の src")

if (NOT WIN32)
    message(FATAL_ERROR "fmgen の headers.h が windows.h を include するので、Windows でだけビルドできる")
endif()

set(FMGEN_SOURCES
    ${FMGEN_SRC_DIR}/fmgen.cpp
    ${FMGEN_SRC_DIR}/opm.cpp
    ${FMGEN_SRC_DIR}/opp.cpp
    ${FMGEN_SRC_DIR}/opz.cpp
    ${FMGEN_SRC_DIR}/opna.cpp
    ${FMGEN_SRC_DIR}/opna_ext.cpp
    ${FMGEN_SRC_DIR}/psg.cpp
    ${FMGEN_SRC_DIR}/fmtimer.cpp
    ${FMGEN_SRC_DIR}/file.cpp
)

# fmgen のヘッダは types.h を自分では include しない
if (MSVC)
    set(FMGEN_OPTIONS /FI"${FMGEN_SRC_DIR}/types.h" /utf-8 /wd4244 /wd4267 /wd4838 /wd4996)
else()
    set(FMGEN_OPTIONS -include "${FMGEN_SRC_DIR}/types.h")
endif()

add_executable(out_hash out_hash.cpp ${FMGEN_SOURCES})
target_include_directories(out_hash PRIVATE ${FMGEN_SRC_DIR})
target_compile_options(out_hash PRIVATE ${FMGEN_OPTIONS})

if (EXISTS "${OPZ_LLE_DIR}/opz_lle.c")
    add_library(opz_lle STATIC ${OPZ_LLE_DIR}/opz_lle.c)
    target_include_directories(opz_lle PUBLIC ${OPZ_LLE_DIR})

    add_executable(opz_cmp opz_cmp.cpp ${FMGEN_SOURCES})
    target_include_directories(opz_cmp PRIVATE ${FMGEN_SRC_DIR})
    target_compile_options(opz_cmp PRIVATE ${FMGEN_OPTIONS})
    target_compile_definitions(opz_cmp PRIVATE private=public protected=public _ALLOW_KEYWORD_MACROS NOMINMAX)
    target_link_libraries(opz_cmp PRIVATE opz_lle)
else()
    message(WARNING "YM2414-LLE が無いので opz_cmp を作らない: ${OPZ_LLE_DIR}")
endif()

if (EXISTS "${NUKED_OPN2_DIR}/ym3438.c" AND EXISTS "${NUKED_OPNB_DIR}/opnb.c")
    add_library(opn_ref STATIC ${NUKED_OPN2_DIR}/ym3438.c ${NUKED_OPNB_DIR}/opnb.c)

    add_executable(opn_cmp opn_cmp.cpp ${FMGEN_SOURCES})
    target_include_directories(opn_cmp PRIVATE ${FMGEN_SRC_DIR})
    target_compile_options(opn_cmp PRIVATE ${FMGEN_OPTIONS})
    target_compile_definitions(opn_cmp PRIVATE private=public protected=public _ALLOW_KEYWORD_MACROS NOMINMAX
        NUKED_OPN2_H="${NUKED_OPN2_DIR}/ym3438.h" NUKED_OPNB_H="${NUKED_OPNB_DIR}/opnb.h")
    target_link_libraries(opn_cmp PRIVATE opn_ref)

    add_executable(ssg_cmp ssg_cmp.cpp ${FMGEN_SOURCES})
    target_include_directories(ssg_cmp PRIVATE ${FMGEN_SRC_DIR})
    target_compile_options(ssg_cmp PRIVATE ${FMGEN_OPTIONS})
    target_compile_definitions(ssg_cmp PRIVATE private=public protected=public _ALLOW_KEYWORD_MACROS NOMINMAX
        NUKED_OPNB_H="${NUKED_OPNB_DIR}/opnb.h")
    target_link_libraries(ssg_cmp PRIVATE opn_ref)
else()
    message(WARNING "Nuked-OPN2 か Nuked-OPNB が無いので opn_cmp と ssg_cmp を作らない: ${NUKED_OPN2_DIR} ${NUKED_OPNB_DIR}")
endif()

if (EXISTS "${YMFM_SRC_DIR}/ymfm_opm.cpp")
    # fmgen の types.h の強制インクルードを ymfm に掛けないため、分けて組む
    add_library(ymfm_ref STATIC ${YMFM_SRC_DIR}/ymfm_opm.cpp ${YMFM_SRC_DIR}/ymfm_opz.cpp)
    target_include_directories(ymfm_ref PUBLIC ${YMFM_SRC_DIR})

    add_executable(opm_cmp opm_cmp.cpp ${FMGEN_SOURCES})
    target_include_directories(opm_cmp PRIVATE ${FMGEN_SRC_DIR})
    target_compile_options(opm_cmp PRIVATE ${FMGEN_OPTIONS})
    target_link_libraries(opm_cmp PRIVATE ymfm_ref)

    if (EXISTS "${NUKED_OPM_DIR}/opm.c")
        # fmgen の opm.h と名前が重なるので、フォルダごとインクルードパスに入れない
        add_library(nuked_ref STATIC ${NUKED_OPM_DIR}/opm.c)
        target_compile_definitions(opm_cmp PRIVATE NUKED_OPM_H="${NUKED_OPM_DIR}/opm.h")
        target_link_libraries(opm_cmp PRIVATE nuked_ref)
    else()
        message(WARNING "Nuked-OPM が無いので、opm_cmp の nuked の組を省く: ${NUKED_OPM_DIR}")
    endif()

    # 内部の値を読むため。アクセス指定は MSVC の名前修飾に入るので、全部を同じ指定で組む
    foreach (t ymfm_ref opm_cmp)
        target_compile_definitions(${t} PRIVATE private=public protected=public _ALLOW_KEYWORD_MACROS NOMINMAX)
    endforeach()
    if (MSVC)
        target_compile_options(ymfm_ref PRIVATE /utf-8)
    endif()
else()
    message(WARNING "ymfm-fix が無いので opm_cmp を作らない: ${YMFM_SRC_DIR}")
endif()
