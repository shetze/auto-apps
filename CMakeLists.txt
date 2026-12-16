cmake_minimum_required (VERSION 3.10)

project(auto-apps)

include(GNUInstallDirs)

find_package (vsomeip3 2.6.0 REQUIRED)
set(CURSES_NEED_NCURSES TRUE)
set(CURSES_NEED_WIDE TRUE)
find_package(Curses REQUIRED)
find_package(OpenSSL REQUIRED)
find_package( Boost 1.75 COMPONENTS system thread log REQUIRED )

# libcaca decodes native multi-frame canvases and ASCII/ANSI artwork.  Keep
# ncursesw as the only terminal renderer (never invoke libcaca's display API).
find_path(LIBCACA_INCLUDE_DIR NAMES caca.h)
find_library(LIBCACA_LIBRARY NAMES caca)
if(NOT LIBCACA_INCLUDE_DIR OR NOT LIBCACA_LIBRARY)
    message(FATAL_ERROR "libcaca development headers/library not found (install libcaca-devel)")
endif()

set (INSTALL_LIB_DIR ${CMAKE_INSTALL_LIBDIR} CACHE PATH "Installation directory for libraries")
set (INSTALL_BIN_DIR ${CMAKE_INSTALL_BINDIR} CACHE PATH "Installation directory for executables")
set (INSTALL_INCLUDE_DIR ${CMAKE_INSTALL_INCLUDEDIR} CACHE PATH "Installation directory for header files")

include_directories (
    ${Boost_INCLUDE_DIR}
    ${VSOMEIP_INCLUDE_DIRS}
)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(multimedia-service mm-service.cpp vsomeip-identity.hpp services.hpp demo-health.hpp mm-demo-health.hpp demo-modes.hpp drive-protocol.hpp radio-stations.cpp
               mm-video.cpp mm-video.hpp mm-video-server.cpp mm-video-server.hpp mm-video-protocol.hpp
               mm-slide-renderer.cpp mm-slide-renderer.hpp mm-slide-server.hpp mm-slide-protocol.hpp controller-measurement-protocol.hpp)
target_include_directories(multimedia-service PRIVATE ${LIBCACA_INCLUDE_DIR})
target_compile_definitions(multimedia-service PRIVATE
    MM_DEFAULT_VIDEO_DIR=\"${CMAKE_INSTALL_FULL_DATADIR}/auto-apps/animations\"
    MM_DEFAULT_SLIDE_DIR=\"${CMAKE_INSTALL_FULL_DATADIR}/auto-apps/slides\")
target_link_libraries(multimedia-service  vsomeip3 ${Boost_LIBRARIES} ${LIBCACA_LIBRARY} pthread)

add_executable(multimedia-client mm-client.cpp controller-auth.cpp controller-auth.hpp mm-video-client.hpp mm-video-protocol.hpp vsomeip-identity.hpp
               mm-client-state.hpp mm-client-load.hpp mm-client-load-keys.hpp controller-dirty-state.hpp demo-health.hpp demo-modes.hpp services.hpp
               drive-protocol.hpp demo-runner.hpp demo-presentation-actions.hpp controller-measurement-protocol.hpp measurement-client.hpp mm-slide-protocol.hpp mm-slide-client.hpp mm-input-status.hpp parking-protocol.hpp
               sensors-protocol.hpp sensors-client-state.hpp)
target_include_directories(multimedia-client PRIVATE ${CURSES_INCLUDE_DIRS})
target_link_libraries(multimedia-client  vsomeip3 ${Boost_LIBRARIES} ${CURSES_LIBRARIES} OpenSSL::Crypto pthread)

add_executable(auto-apps-profile-config auto-apps-profile-config.cpp demo-profiles.hpp demo-profile-store.hpp demo-shared-mutex.hpp)
target_link_libraries(auto-apps-profile-config pthread)

add_executable(engine-service engine-service.cpp vsomeip-identity.hpp services.hpp demo-health.hpp engine-memory.hpp demo-modes.hpp drive-protocol.hpp vehicle-dynamics.hpp)
target_link_libraries(engine-service  vsomeip3 ${Boost_LIBRARIES} pthread)

add_executable(controller-service controller-service.cpp controller-auto-policy.hpp controller-health-diagnostics.hpp vsomeip-identity.hpp controller-systemd.hpp
               controller-protocol.hpp controller-measurement-protocol.hpp controller-measurements.hpp demo-tuning.hpp services.hpp demo-health.hpp drive-protocol.hpp drive-state-machine.hpp parking-assistant.hpp parking-protocol.hpp)
target_link_libraries(controller-service vsomeip3 ${Boost_LIBRARIES})
find_package(PkgConfig REQUIRED)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
add_executable(controller-host-agent controller-host-agent.cpp controller-systemd.cpp controller-agent-scope.hpp controller-host-ipc.hpp
               controller-systemd.hpp controller-systemd-notify.hpp controller-systemd-socket.hpp controller-protocol.hpp)
target_link_libraries(controller-host-agent pthread PkgConfig::SYSTEMD)

add_executable(controller-qm-agent controller-qm-agent.cpp vsomeip-identity.hpp controller-host-ipc.hpp
               controller-protocol.hpp services.hpp)
target_link_libraries(controller-qm-agent vsomeip3 ${Boost_LIBRARIES})

add_executable(sensors-service sensors-service.cpp vsomeip-identity.hpp sensors-simulation.cpp
               sensors-activation.hpp sensors-simulation.hpp sensors-protocol.hpp
               sensors-health.hpp demo-health.hpp services.hpp parking-protocol.hpp drive-protocol.hpp)
target_link_libraries(sensors-service vsomeip3 ${Boost_LIBRARIES})

install (
    TARGETS multimedia-service multimedia-client engine-service sensors-service
            controller-service controller-qm-agent controller-host-agent auto-apps-profile-config
    RUNTIME DESTINATION "${INSTALL_BIN_DIR}" COMPONENT bin
)

install(PROGRAMS radio DESTINATION "${INSTALL_BIN_DIR}")
install(PROGRAMS tools/auto-apps-presentation DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/auto-apps")
install(PROGRAMS tools/auto-apps-profile-generator DESTINATION "lib/systemd/system-generators")
install(FILES config/auto-apps-config.service DESTINATION "lib/systemd/system")

# Every application gets its stable SOME/IP client ID while retaining the
# shared Unix-domain routingmanagerd IPC path.  The host/partition global
# /etc/vsomeip.json is deliberately not overwritten.
install(FILES config/vsomeip-ipc.json
        DESTINATION "${CMAKE_INSTALL_DATADIR}/auto-apps")

# The native QM agent must not inherit the TCP-routing configuration from QM
# /etc/vsomeip.json.  Generate an agent-only UDS config at each start.
install(PROGRAMS tools/configure-qm-agent-vsomeip.py
        DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/auto-apps")

# Pack an immediately playable 100x30/10fps sample into RPM and container.
install(DIRECTORY animations/
        DESTINATION "${CMAKE_INSTALL_DATADIR}/auto-apps/animations"
        FILES_MATCHING PATTERN "*.caca" PATTERN "*.ansi" PATTERN "*.ans"
        PATTERN "*.txt" PATTERN "*.asc" PATTERN "*.fps")

install(DIRECTORY docs/presentation/slides/ DESTINATION "${CMAKE_INSTALL_DATADIR}/auto-apps/slides"
        FILES_MATCHING PATTERN "*.json")

install(FILES docs/presentation/audio-chapters/recording-cuts.json
        DESTINATION "${CMAKE_INSTALL_DATADIR}/auto-apps/presentation")

include(CTest)
if(BUILD_TESTING)
    add_executable(parking-assistant-test tests/parking-assistant-test.cpp sensors-simulation.cpp
                   parking-assistant.hpp parking-protocol.hpp vehicle-dynamics.hpp drive-state-machine.hpp sensors-activation.hpp)
    target_include_directories(parking-assistant-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME parking-assistant-test COMMAND parking-assistant-test)
    add_executable(vehicle-drive-test tests/vehicle-drive-test.cpp vehicle-dynamics.hpp drive-state-machine.hpp)
    target_include_directories(vehicle-drive-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME vehicle-drive-test COMMAND vehicle-drive-test)
    add_executable(mm-client-load-test tests/mm-client-load-test.cpp mm-client-load.hpp)
    target_include_directories(mm-client-load-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(mm-client-load-test pthread)
    add_test(NAME mm-client-load-test COMMAND mm-client-load-test)
    set_tests_properties(mm-client-load-test PROPERTIES TIMEOUT 20)
    add_executable(mm-client-load-keys-test tests/mm-client-load-keys-test.cpp mm-client-load-keys.hpp)
    target_include_directories(mm-client-load-keys-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CURSES_INCLUDE_DIRS})
    target_link_libraries(mm-client-load-keys-test ${CURSES_LIBRARIES})
    add_test(NAME mm-client-load-keys-test COMMAND mm-client-load-keys-test)
    set_tests_properties(mm-client-load-keys-test PROPERTIES TIMEOUT 10)
    add_executable(presentation-evidence-test tests/presentation-evidence-test.cpp controller-measurements.hpp controller-measurement-protocol.hpp measurement-client.hpp)
    target_include_directories(presentation-evidence-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME presentation-evidence-test COMMAND presentation-evidence-test)
    add_executable(mm-slide-test tests/mm-slide-test.cpp mm-slide-renderer.cpp)
    target_include_directories(mm-slide-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(mm-slide-test pthread)
    add_test(NAME mm-slide-test COMMAND mm-slide-test "${CMAKE_CURRENT_SOURCE_DIR}/docs/presentation/slides")
    add_executable(drive-runner-test tests/drive-runner-test.cpp drive-protocol.hpp demo-runner.hpp demo-presentation-actions.hpp mm-input-status.hpp)
    target_include_directories(drive-runner-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME drive-runner-test COMMAND drive-runner-test
             "${CMAKE_CURRENT_SOURCE_DIR}/docs/presentation/presentation.demo"
             "${CMAKE_CURRENT_SOURCE_DIR}/docs/presentation/presentation.md")
    add_executable(demo-shared-mutex-test tests/demo-shared-mutex-test.cpp demo-shared-mutex.hpp demo-mutex-metrics.hpp)
    target_include_directories(demo-shared-mutex-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(demo-shared-mutex-test pthread)
    add_test(NAME demo-shared-mutex-test COMMAND demo-shared-mutex-test)
    set_tests_properties(demo-shared-mutex-test PROPERTIES TIMEOUT 20)
    add_executable(controller-auth-test tests/controller-auth-test.cpp controller-auth.cpp controller-auth.hpp)
    target_include_directories(controller-auth-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(controller-auth-test OpenSSL::Crypto pthread)
    add_test(NAME controller-auth-test COMMAND controller-auth-test
             "${CMAKE_CURRENT_SOURCE_DIR}/config/controller-password.hash")
    add_executable(demo-cpu-test tests/demo-cpu-test.cpp demo-cpu.hpp demo-health.hpp)
    target_include_directories(demo-cpu-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(demo-cpu-test pthread)
    add_test(NAME demo-cpu-test COMMAND demo-cpu-test)
    add_executable(controller-auto-policy-test tests/controller-auto-policy-test.cpp
                   controller-auto-policy.hpp demo-health.hpp)
    target_include_directories(controller-auto-policy-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME controller-auto-policy-test COMMAND controller-auto-policy-test)
    add_executable(controller-host-ipc-test tests/controller-host-ipc-test.cpp
                   controller-host-ipc.hpp controller-protocol.hpp)
    target_include_directories(controller-host-ipc-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(controller-host-ipc-test pthread)
    add_test(NAME controller-host-ipc-test COMMAND controller-host-ipc-test)
    add_executable(controller-systemd-socket-test tests/controller-systemd-socket-test.cpp
                   controller-systemd-socket.hpp controller-host-ipc.hpp controller-protocol.hpp)
    target_include_directories(controller-systemd-socket-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME controller-systemd-socket-test COMMAND controller-systemd-socket-test)
    add_executable(controller-systemd-notify-test tests/controller-systemd-notify-test.cpp
                   controller-systemd-notify.hpp)
    target_include_directories(controller-systemd-notify-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME controller-systemd-notify-test COMMAND controller-systemd-notify-test)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME presentation-packaging-test COMMAND ${Python3_EXECUTABLE}
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-presentation-packaging.py)
        add_test(NAME presentation-host-test COMMAND ${Python3_EXECUTABLE}
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-presentation-host.py)
        add_test(NAME demo-profile-generator-test COMMAND ${Python3_EXECUTABLE}
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-demo-profile-generator.py
                 $<TARGET_FILE:auto-apps-profile-config>)
        add_test(NAME qm-agent-config-test COMMAND ${Python3_EXECUTABLE}
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-qm-agent-config.py)
        add_test(NAME vsomeip-ipc-deployment-test COMMAND ${Python3_EXECUTABLE}
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-vsomeip-ipc-deployment.py)
        add_test(NAME controller-socket-deployment-test COMMAND ${Python3_EXECUTABLE}
                 ${CMAKE_CURRENT_SOURCE_DIR}/tests/test-controller-socket-deployment.py)
    endif()
    add_executable(controller-test tests/controller-test.cpp controller-agent-scope.hpp controller-protocol.hpp
                   controller-systemd.hpp controller-ui-state.hpp demo-tuning.hpp
                   fast-warning.hpp)
    target_include_directories(controller-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(controller-test pthread)
    add_test(NAME controller-test COMMAND controller-test)
    add_executable(controller-session-test tests/controller-session-test.cpp controller-dirty-state.hpp mm-client-state.hpp)
    target_include_directories(controller-session-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME controller-session-test COMMAND controller-session-test)
    add_executable(demo-profiles-test tests/demo-profiles-test.cpp)
    target_include_directories(demo-profiles-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME demo-profiles-test COMMAND demo-profiles-test ${CMAKE_CURRENT_SOURCE_DIR}/config/profiles/defaults)
    add_executable(demo-modes-test tests/demo-modes-test.cpp demo-modes.hpp
                   mm-client-state.hpp mm-demo-health.hpp)
    target_include_directories(demo-modes-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME demo-modes-test COMMAND demo-modes-test)
    add_executable(mm-video-test tests/mm-video-test.cpp mm-video.cpp mm-video.hpp)
    target_include_directories(mm-video-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${LIBCACA_INCLUDE_DIR})
    target_link_libraries(mm-video-test ${LIBCACA_LIBRARY})
    target_compile_definitions(mm-video-test PRIVATE
        VIDEO_DEMO_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/animations/city-traffic.ansi\")
    add_test(NAME mm-video-test COMMAND mm-video-test)
    add_executable(mm-video-stream-test tests/mm-video-stream-test.cpp mm-video-client.hpp mm-video-protocol.hpp)
    target_include_directories(mm-video-stream-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(mm-video-stream-test pthread)
    add_test(NAME mm-video-stream-test COMMAND mm-video-stream-test)
    add_executable(mm-video-server-test tests/mm-video-server-test.cpp mm-video.cpp mm-video-server.cpp)
    target_include_directories(mm-video-server-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${LIBCACA_INCLUDE_DIR})
    target_link_libraries(mm-video-server-test ${LIBCACA_LIBRARY} pthread)
    add_test(NAME mm-video-server-test COMMAND mm-video-server-test)

    add_executable(sensors-health-test tests/sensors-health-test.cpp sensors-health.hpp demo-health.hpp controller-health-diagnostics.hpp)
    target_include_directories(sensors-health-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME sensors-health-test COMMAND sensors-health-test)
    add_executable(sensors-test tests/sensors-test.cpp sensors-simulation.cpp
                   sensors-protocol.hpp sensors-client-state.hpp sensors-activation.hpp)
    target_include_directories(sensors-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME sensors-test COMMAND sensors-test)
    add_executable(demo-health-test tests/demo-health-test.cpp
                   demo-health.hpp engine-memory.hpp mm-client-state.hpp)
    target_include_directories(demo-health-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME demo-health-test COMMAND demo-health-test)
    add_executable(mm-demo-health-test tests/mm-demo-health-test.cpp
                   demo-health.hpp mm-demo-health.hpp mm-client-state.hpp)
    target_include_directories(mm-demo-health-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME mm-demo-health-test COMMAND mm-demo-health-test)
endif()
