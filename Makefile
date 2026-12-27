CORE = components/cerberus
.PHONY: test clean
# I can test the lock readings and the pictures without plugging in the board.
test:
	@mkdir -p build
	@$(CXX) -std=c++17 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -I$(CORE) \
		tests/test.cpp $(CORE)/face.cpp $(CORE)/mood.cpp -o build/test
	@ASAN_OPTIONS=detect_leaks=0 ./build/test
clean:
	rm -rf build
