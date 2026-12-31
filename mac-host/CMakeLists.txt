set(server ../third_party/sunshine/src/dock)
add_executable(WirelessDockHost MACOSX_BUNDLE main.mm workspace.mm pointer_controller.mm focus_panel.mm windows_input.mm quick_brightness.mm ${server}/host.cpp)
set_source_files_properties(workspace.mm pointer_controller.mm focus_panel.mm windows_input.mm quick_brightness.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_compile_definitions(WirelessDockHost PRIVATE WD_VERSION="${WD_VERSION}")
target_include_directories(WirelessDockHost PRIVATE ${server})
target_link_libraries(WirelessDockHost PRIVATE wd_updates wd_transport wd_panel_bridge wd_capture wd_displays wd_input wd_handoff Qt6::Widgets
  "-framework Carbon" "-framework ApplicationServices" "-framework ServiceManagement" "-framework Foundation" "-framework CoreGraphics" "-framework AppKit")
set_target_properties(WirelessDockHost PROPERTIES AUTOMOC ON OBJCXX_STANDARD 17
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in")
if(BUILD_TESTING)
    add_executable(wd_host_trial EXCLUDE_FROM_ALL ../tests/host_trial.mm ${server}/host.cpp)
    set_target_properties(wd_host_trial PROPERTIES AUTOMOC ON OBJCXX_STANDARD 17)
    target_include_directories(wd_host_trial PRIVATE ${server})
    target_link_libraries(wd_host_trial PRIVATE wd_transport wd_capture wd_displays wd_input Qt6::Widgets "-framework CoreGraphics")

    add_executable(wd_handoff_probe MACOSX_BUNDLE EXCLUDE_FROM_ALL
        ../tests/handoff_main.mm ../tests/handoff_check.mm focus_panel.mm windows_input.mm)
    set_target_properties(wd_handoff_probe PROPERTIES OBJCXX_STANDARD 17
        MACOSX_BUNDLE_GUI_IDENTIFIER local.wirelessdock.HandoffProbe)
    target_compile_definitions(wd_handoff_probe PRIVATE WD_HANDOFF_CHECK)
    target_compile_options(wd_handoff_probe PRIVATE -fobjc-arc)
    target_link_libraries(wd_handoff_probe PRIVATE wd_input "-framework ScreenCaptureKit"
        "-framework AppKit" "-framework Carbon" "-framework CoreGraphics" "-framework ApplicationServices")

    add_executable(wd_windows_input_test windows_input_test.mm windows_input.mm)
    set_target_properties(wd_windows_input_test PROPERTIES OBJCXX_STANDARD 17)
    target_compile_options(wd_windows_input_test PRIVATE -fobjc-arc)
    target_link_libraries(wd_windows_input_test PRIVATE Qt6::Core "-framework AppKit" "-framework Carbon" "-framework ApplicationServices" "-framework CoreGraphics")
    add_test(NAME windows_input COMMAND wd_windows_input_test)

    add_executable(wd_focus_panel_test focus_test.mm focus_panel.mm windows_input.mm)
    set_target_properties(wd_focus_panel_test PROPERTIES OBJCXX_STANDARD 17)
    target_compile_options(wd_focus_panel_test PRIVATE -fobjc-arc)
    target_link_libraries(wd_focus_panel_test PRIVATE Qt6::Gui "-framework AppKit" "-framework Carbon" "-framework CoreGraphics" "-framework ApplicationServices")
    add_test(NAME focus_panel COMMAND wd_focus_panel_test)
    add_executable(wd_quick_test quick_test.mm quick_brightness.mm)
    set_target_properties(wd_quick_test PROPERTIES OBJCXX_STANDARD 17)
    target_compile_options(wd_quick_test PRIVATE -fobjc-arc)
    target_link_libraries(wd_quick_test PRIVATE wd_ui "-framework Foundation" "-framework AppKit")
    add_test(NAME quick_brightness COMMAND wd_quick_test)
endif()
