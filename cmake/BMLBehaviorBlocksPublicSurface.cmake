# Public C++ Behavior domains and named Virtools Building Block adapters.
#
# One explicit inventory drives source-tree validation, installation, and
# independent-header compilation. Adding an adapter in only one of those
# places is therefore a configuration error rather than a broken SDK package.
set(BML_BEHAVIOR_CPP_PUBLIC_RELATIVE_HEADERS
        BML/Behavior.hpp
        BML/BehaviorDescription.hpp
        BML/BehaviorEdit.hpp
)

set(BML_PUBLIC_BEHAVIOR_CPP_HEADERS)
foreach(BML_BEHAVIOR_CPP_PUBLIC_RELATIVE_HEADER
        IN LISTS BML_BEHAVIOR_CPP_PUBLIC_RELATIVE_HEADERS)
    list(APPEND BML_PUBLIC_BEHAVIOR_CPP_HEADERS
            "${BML_INCLUDE_DIR}/${BML_BEHAVIOR_CPP_PUBLIC_RELATIVE_HEADER}")
endforeach()

set(BML_PUBLIC_BEHAVIOR_CPP_DETAIL_HEADERS
        ${BML_INCLUDE_DIR}/BML/Detail/Api.hpp)

set(BML_BEHAVIOR_BLOCK_PUBLIC_RELATIVE_HEADERS
        BML/BB/Force.h
        BML/BB/Force.hpp
        BML/BB/Logics.h
        BML/BB/Logics.hpp
        BML/BB/Messages.h
        BML/BB/Messages.hpp
        BML/BB/Objects.h
        BML/BB/Objects.hpp
        BML/BB/Physics.h
        BML/BB/Physics.hpp
        BML/BB/Recipe.h
        BML/BB/Recipe.hpp
        BML/BB/Text.h
)
set(BML_PUBLIC_BEHAVIOR_BLOCK_HEADERS)
foreach(BML_BEHAVIOR_BLOCK_PUBLIC_RELATIVE_HEADER
        IN LISTS BML_BEHAVIOR_BLOCK_PUBLIC_RELATIVE_HEADERS)
    set(BML_BEHAVIOR_BLOCK_PUBLIC_HEADER
            "${BML_INCLUDE_DIR}/${BML_BEHAVIOR_BLOCK_PUBLIC_RELATIVE_HEADER}")
    if(NOT EXISTS "${BML_BEHAVIOR_BLOCK_PUBLIC_HEADER}")
        message(FATAL_ERROR
                "Behavior Blocks public-surface inventory names a missing file: "
                "${BML_BEHAVIOR_BLOCK_PUBLIC_HEADER}")
    endif()
    list(APPEND BML_PUBLIC_BEHAVIOR_BLOCK_HEADERS
            "${BML_BEHAVIOR_BLOCK_PUBLIC_HEADER}")
endforeach()

file(GLOB BML_BEHAVIOR_BLOCK_DISCOVERED_HEADERS
        RELATIVE "${BML_INCLUDE_DIR}"
        "${BML_INCLUDE_DIR}/BML/BB/*.h"
        "${BML_INCLUDE_DIR}/BML/BB/*.hpp")
list(SORT BML_BEHAVIOR_BLOCK_DISCOVERED_HEADERS)

set(BML_BEHAVIOR_BLOCK_INVENTORIED_HEADERS
        ${BML_BEHAVIOR_BLOCK_PUBLIC_RELATIVE_HEADERS})
list(SORT BML_BEHAVIOR_BLOCK_INVENTORIED_HEADERS)
if(NOT BML_BEHAVIOR_BLOCK_DISCOVERED_HEADERS STREQUAL
       BML_BEHAVIOR_BLOCK_INVENTORIED_HEADERS)
    message(FATAL_ERROR
            "Behavior Blocks public headers and inventory differ.\n"
            "On disk: ${BML_BEHAVIOR_BLOCK_DISCOVERED_HEADERS}\n"
            "Inventory: ${BML_BEHAVIOR_BLOCK_INVENTORIED_HEADERS}")
endif()
