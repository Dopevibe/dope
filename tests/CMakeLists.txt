add_executable(dope_tests
    TestMain.cpp
    TestDatabase.cpp
    TestDownloadState.cpp
    TestEventBus.cpp
    TestUiModel.cpp
    TestDirectDownloader.cpp
    TestTorrentEngine.cpp
    TestBrowserMedia.cpp
    TestUpdateChecker.cpp
)

target_link_libraries(dope_tests PRIVATE dope_ui dope_core Qt6::Widgets)

add_test(NAME CoreTestSuite COMMAND dope_tests)
