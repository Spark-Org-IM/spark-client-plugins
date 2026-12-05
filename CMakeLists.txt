cmake_minimum_required(VERSION 3.20)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" SPARK_PLUGINS_VERSION_LINE
     LIMIT_COUNT 1)
string(STRIP "${SPARK_PLUGINS_VERSION_LINE}" SPARK_PLUGINS_VERSION_LINE)
if(NOT SPARK_PLUGINS_VERSION_LINE MATCHES "^([0-9]+\.[0-9]+\.[0-9]+)$")
  message(FATAL_ERROR "VERSION must be a SemVer, e.g. 0.1.0")
endif()
project(spark-client-plugins VERSION ${SPARK_PLUGINS_VERSION_LINE} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(MSVC)
  set(SPARK_PLUGINS_WARNING_FLAGS /W4 /permissive- /utf-8)
else()
  set(SPARK_PLUGINS_WARNING_FLAGS -Wall -Wextra -Wpedantic)
endif()

include(GNUInstallDirs)

option(SPARK_PLUGINS_BUILD_TESTS "Build the plugin tests" ON)

# ---------------------------------------------------------------------------
# Plugin SDK
#
# The plugins only use the stable C ABI and SDK adapter shipped by the client.
# Point this at an installed sparkapp-core (/usr/include/spark-client) or at a
# spark-client source checkout (its top-level src/ directory). Nothing here
# includes or links the host implementation.
# ---------------------------------------------------------------------------
set(SPARK_PLUGIN_SDK_INCLUDE_DIR "" CACHE PATH
    "Directory containing plugin/api.h and plugin/sdk.h")
if(NOT SPARK_PLUGIN_SDK_INCLUDE_DIR)
  find_path(SPARK_PLUGIN_SDK_INCLUDE_DIR
    NAMES plugin/api.h
    HINTS
      "${CMAKE_INSTALL_PREFIX}/include/spark-client"
      /usr/local/include/spark-client
      /usr/include/spark-client)
endif()
if(NOT EXISTS "${SPARK_PLUGIN_SDK_INCLUDE_DIR}/plugin/api.h")
  message(FATAL_ERROR
    "Plugin SDK headers not found. Install sparkapp-core or pass "
    "-DSPARK_PLUGIN_SDK_INCLUDE_DIR=<spark-client>/src")
endif()
message(STATUS "Spark plugin SDK: ${SPARK_PLUGIN_SDK_INCLUDE_DIR}")

# Vendored nlohmann/json, used by the plugins only.
add_library(spark_plugin_json INTERFACE)
target_include_directories(spark_plugin_json INTERFACE
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party")

# ---------------------------------------------------------------------------
# Plugins
# ---------------------------------------------------------------------------
function(spark_add_plugin target)
  add_library(${target} MODULE ${ARGN})
  target_include_directories(${target} PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(${target} PRIVATE spark_plugin_json)
  target_compile_options(${target} PRIVATE ${SPARK_PLUGINS_WARNING_FLAGS})
  # Hyphenated names match the host binaries (spark-client / spark-tui /
  # spark-gui) and the plugin ids.
  set_target_properties(${target} PROPERTIES PREFIX "")
  install(TARGETS ${target}
          LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/spark-client/plugins")
endfunction()

# Extensions contribute pages through the ABI 2 view model instead of one-shot
# actions. They are still plain modules: no link to the client's core.
#
# Sources include each other as "forum/<file>.h", so plugins/ is on the
# include path and the directory name doubles as the include prefix.
function(spark_add_extension target output_name)
  add_library(${target} MODULE ${ARGN})
  target_include_directories(${target} PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(${target} PRIVATE spark_plugin_json)
  target_compile_options(${target} PRIVATE ${SPARK_PLUGINS_WARNING_FLAGS})
  target_compile_definitions(${target} PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  set_target_properties(${target} PROPERTIES
    PREFIX ""
    OUTPUT_NAME ${output_name})
  install(TARGETS ${target}
          LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/spark-client/plugins")
endfunction()

spark_add_plugin(spark-manage-news plugins/manage-news/manage_news.cpp)
spark_add_plugin(spark-manage-forum
  plugins/manage-forum/manage_forum.cpp
  plugins/manage-forum/moderation.cpp)

spark_add_extension(spark-extension-forum sparkapp-extension-forum
  plugins/forum/plugin.cpp
  plugins/forum/client.cpp
  plugins/forum/models.cpp
  plugins/forum/text.cpp
  plugins/forum/view.cpp)

spark_add_extension(spark-extension-platform sparkapp-extension-platform
  plugins/platform/plugin.cpp
  plugins/platform/view.cpp)

# The service-source page reads and edits the client's own instance addresses
# through the host callbacks; it never talks to a server itself.
spark_add_extension(spark-extension-service-source
  sparkapp-extension-service-source
  plugins/service-source/plugin.cpp
  plugins/service-source/view.cpp)

spark_add_extension(spark-extension-contact sparkapp-extension-contact
  plugins/contact/plugin.cpp
  plugins/contact/view.cpp
  plugins/contact/members_view.cpp)

spark_add_extension(spark-extension-news sparkapp-extension-news
  plugins/news/plugin.cpp
  plugins/news/view.cpp)

# Search reuses the three detail renderers so a result opens exactly like the
# page it came from.
spark_add_extension(spark-extension-search sparkapp-extension-search
  plugins/search/plugin.cpp
  plugins/search/view.cpp
  plugins/news/view.cpp
  plugins/contact/view.cpp
  plugins/platform/view.cpp)

spark_add_extension(spark-extension-home sparkapp-extension-home
  plugins/home/plugin.cpp
  plugins/home/view.cpp
  plugins/home/notices_view.cpp
  plugins/news/view.cpp)

# The account extension holds the signed-in user's self-service pages. It is
# the only extension that writes to the account, so it needs the profile.write
# scope on the client's token.
spark_add_extension(spark-extension-account sparkapp-extension-account
  plugins/account/plugin.cpp
  plugins/account/view.cpp)

if(SPARK_PLUGINS_BUILD_TESTS AND UNIX)
  enable_testing()
  add_executable(spark-plugin-tests tests/test_plugins.cpp)
  target_include_directories(spark-plugin-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}")
  target_link_libraries(spark-plugin-tests PRIVATE
    spark_plugin_json
    ${CMAKE_DL_LIBS})
  target_compile_options(spark-plugin-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-plugin-tests COMMAND spark-plugin-tests
           "$<TARGET_FILE:spark-manage-news>"
           "$<TARGET_FILE:spark-manage-forum>")

  # The forum extension is unit-tested instead of only being loaded: its JSON
  # parsing and view rendering are the part that is worth covering.
  add_executable(spark-extension-forum-tests
    plugins/forum/tests/test_forum.cpp
    plugins/forum/client.cpp
    plugins/forum/models.cpp
    plugins/forum/text.cpp
    plugins/forum/view.cpp
  )
  target_include_directories(spark-extension-forum-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(spark-extension-forum-tests PRIVATE spark_plugin_json)
  target_compile_definitions(spark-extension-forum-tests PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  target_compile_options(spark-extension-forum-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-extension-forum-tests
           COMMAND spark-extension-forum-tests)

  # The platform extension is mostly JSON shaping and text wrapping, which is
  # exactly what a unit test can cover without a host.
  add_executable(spark-extension-platform-tests
    plugins/platform/tests/test_platform.cpp
    plugins/platform/view.cpp
  )
  target_include_directories(spark-extension-platform-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(spark-extension-platform-tests PRIVATE spark_plugin_json)
  target_compile_definitions(spark-extension-platform-tests PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  target_compile_options(spark-extension-platform-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-extension-platform-tests
           COMMAND spark-extension-platform-tests)

  # The service-source page is pure JSON shaping over instance_info(); the
  # submit path needs a host and is exercised through the frontend.
  add_executable(spark-extension-service-source-tests
    plugins/service-source/tests/test_service_source.cpp
    plugins/service-source/view.cpp
  )
  target_include_directories(spark-extension-service-source-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(spark-extension-service-source-tests PRIVATE
    spark_plugin_json)
  target_compile_definitions(spark-extension-service-source-tests PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  target_compile_options(spark-extension-service-source-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-extension-service-source-tests
           COMMAND spark-extension-service-source-tests)

  add_executable(spark-extension-contact-tests
    plugins/contact/tests/test_contact.cpp
    plugins/contact/view.cpp
  )
  target_include_directories(spark-extension-contact-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(spark-extension-contact-tests PRIVATE spark_plugin_json)
  target_compile_definitions(spark-extension-contact-tests PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  target_compile_options(spark-extension-contact-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-extension-contact-tests
           COMMAND spark-extension-contact-tests)

  # The member directory shares the contact extension, so it gets its own test
  # binary over the same sources.
  add_executable(spark-extension-contact-members-tests
    plugins/contact/tests/test_members.cpp
    plugins/contact/view.cpp
    plugins/contact/members_view.cpp
  )
  target_include_directories(spark-extension-contact-members-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(spark-extension-contact-members-tests PRIVATE
    spark_plugin_json)
  target_compile_definitions(spark-extension-contact-members-tests PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  target_compile_options(spark-extension-contact-members-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-extension-contact-members-tests
           COMMAND spark-extension-contact-members-tests)

  add_executable(spark-extension-news-tests
    plugins/news/tests/test_news.cpp
    plugins/news/view.cpp
  )
  target_include_directories(spark-extension-news-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(spark-extension-news-tests PRIVATE spark_plugin_json)
  target_compile_definitions(spark-extension-news-tests PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  target_compile_options(spark-extension-news-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-extension-news-tests
           COMMAND spark-extension-news-tests)

  add_executable(spark-extension-search-tests
    plugins/search/tests/test_search.cpp
    plugins/search/view.cpp
    plugins/news/view.cpp
    plugins/contact/view.cpp
    plugins/platform/view.cpp
  )
  target_include_directories(spark-extension-search-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(spark-extension-search-tests PRIVATE spark_plugin_json)
  target_compile_definitions(spark-extension-search-tests PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  target_compile_options(spark-extension-search-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-extension-search-tests
           COMMAND spark-extension-search-tests)

  add_executable(spark-extension-home-tests
    plugins/home/tests/test_home.cpp
    plugins/home/view.cpp
    plugins/news/view.cpp
  )
  target_include_directories(spark-extension-home-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(spark-extension-home-tests PRIVATE spark_plugin_json)
  target_compile_definitions(spark-extension-home-tests PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  target_compile_options(spark-extension-home-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-extension-home-tests
           COMMAND spark-extension-home-tests)

  add_executable(spark-extension-home-notices-tests
    plugins/home/tests/test_notices.cpp
    plugins/home/view.cpp
    plugins/home/notices_view.cpp
    plugins/news/view.cpp
  )
  target_include_directories(spark-extension-home-notices-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(spark-extension-home-notices-tests PRIVATE
    spark_plugin_json)
  target_compile_definitions(spark-extension-home-notices-tests PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  target_compile_options(spark-extension-home-notices-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-extension-home-notices-tests
           COMMAND spark-extension-home-notices-tests)

  # The account extension's JSON shaping is unit-tested; its submit paths reach
  # the network and are exercised through a frontend against a live server.
  add_executable(spark-extension-account-tests
    plugins/account/tests/test_account.cpp
    plugins/account/view.cpp
  )
  target_include_directories(spark-extension-account-tests PRIVATE
    "${SPARK_PLUGIN_SDK_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/plugins")
  target_link_libraries(spark-extension-account-tests PRIVATE spark_plugin_json)
  target_compile_definitions(spark-extension-account-tests PRIVATE
    SPARK_PLUGIN_VERSION="${PROJECT_VERSION}")
  target_compile_options(spark-extension-account-tests PRIVATE
    ${SPARK_PLUGINS_WARNING_FLAGS})
  add_test(NAME spark-extension-account-tests
           COMMAND spark-extension-account-tests)
endif()
