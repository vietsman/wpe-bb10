configure_file(wpe-platform-bb10.pc.in ${CMAKE_BINARY_DIR}/wpe-platform-bb10-${WPE_API_VERSION}.pc @ONLY)
configure_file(wpe-platform-bb10-uninstalled.pc.in ${CMAKE_BINARY_DIR}/wpe-platform-bb10-${WPE_API_VERSION}-uninstalled.pc @ONLY)

set(WPEPlatformBB10_SOURCES
    ${WEBKIT_DIR}/WPEPlatform/wpe/bb10/WPEDisplayBB10.cpp
    ${WEBKIT_DIR}/WPEPlatform/wpe/bb10/WPEScreenBB10.cpp
    ${WEBKIT_DIR}/WPEPlatform/wpe/bb10/WPEToplevelBB10.cpp
    ${WEBKIT_DIR}/WPEPlatform/wpe/bb10/WPEViewBB10.cpp
)

set(WPEPlatformBB10_INSTALLED_HEADERS
    ${WEBKIT_DIR}/WPEPlatform/wpe/bb10/WPEDisplayBB10.h
    ${WEBKIT_DIR}/WPEPlatform/wpe/bb10/WPEScreenBB10.h
    ${WEBKIT_DIR}/WPEPlatform/wpe/bb10/WPEToplevelBB10.h
    ${WEBKIT_DIR}/WPEPlatform/wpe/bb10/WPEViewBB10.h
    ${WEBKIT_DIR}/WPEPlatform/wpe/bb10/wpe-bb10.h
)

set(WPEPlatformBB10_PRIVATE_INCLUDE_DIRECTORIES
    ${WPEPlatform_PRIVATE_INCLUDE_DIRECTORIES}
    "${WEBKIT_DIR}/WPEPlatform/wpe/bb10"
)

add_library(WPEPlatformBB10 OBJECT ${WPEPlatformBB10_SOURCES})
target_compile_options(WPEPlatformBB10 PRIVATE ${DEVELOPER_MODE_CXX_FLAGS})
target_include_directories(WPEPlatformBB10 PRIVATE ${WPEPlatformBB10_PRIVATE_INCLUDE_DIRECTORIES})
target_include_directories(WPEPlatformBB10 SYSTEM PRIVATE ${WPEPlatform_SYSTEM_INCLUDE_DIRECTORIES})
target_link_libraries(WPEPlatformBB10
    Epoxy::Epoxy
    GLib::Gio
    WebKit::WTF
    XkbCommon::XkbCommon
    bmalloc
    screen
)
add_dependencies(WPEPlatformBB10 WPEPlatformGeneratedEnumTypesHeader)

set_target_properties(WPEPlatformBB10 PROPERTIES
    SOURCES_FOR_INTROSPECTION "${WPEPlatformBB10_INSTALLED_HEADERS};${WPEPlatformBB10_SOURCES}"
)

install(FILES "${CMAKE_BINARY_DIR}/wpe-platform-bb10-${WPE_API_VERSION}.pc"
        DESTINATION "${LIB_INSTALL_DIR}/pkgconfig"
        COMPONENT "Development"
)

install(FILES ${WPEPlatformBB10_INSTALLED_HEADERS}
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/wpe-webkit-${WPE_API_VERSION}/wpe-platform/wpe/bb10"
        COMPONENT "Development"
)
