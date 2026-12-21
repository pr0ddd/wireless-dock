set(server ../sunshine/src/dock)
add_executable(WirelessDockHost MACOSX_BUNDLE main.mm ${server}/host.cpp)
target_include_directories(WirelessDockHost PRIVATE ${server})
target_link_libraries(WirelessDockHost PRIVATE wd_transport wd_panel_bridge wd_capture wd_displays wd_input Qt6::Widgets
  "-framework ServiceManagement" "-framework Foundation" "-framework CoreGraphics")
set_target_properties(WirelessDockHost PROPERTIES AUTOMOC ON OBJCXX_STANDARD 17
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in")
