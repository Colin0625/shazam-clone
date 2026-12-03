CXX = g++-14
INC = -std=c++23 -Iinclude -I/usr/local/include
LINK = -L/usr/local/lib -lminiaudio -pthread -ldl -lm

build:
	$(CXX) $(INC) main.cpp $(LINK) -o fingerprinter.out

optimize:
	$(CXX) $(INC) main.cpp $(LINK) -O3 -o fingerprinter.out

shazam:
	$(CXX) $(INC) shazam.cpp $(LINK) -O3 -o shazam.out