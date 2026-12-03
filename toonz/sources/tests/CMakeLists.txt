# Unit tests, built with -DWITH_TESTS=ON and run with ctest. The executables sit
# next to the application's libraries.

add_executable(test_shapetween test_shapetween.cpp testing.h)
target_link_libraries(test_shapetween Qt5::Gui tnzcore tnzbase toonzlib)
add_test(NAME shapetween COMMAND test_shapetween
    WORKING_DIRECTORY $<TARGET_FILE_DIR:tnzcore>)
