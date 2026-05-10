CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -pedantic

TARGET := c2cdm.exe
SOURCES := \
	src/c2cdm.cpp \
	src/compiler/lexer.cpp \
	src/compiler/parser.cpp \
	src/compiler/sema.cpp \
	src/compiler/codegen.cpp \
	src/compiler/compiler.cpp

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SOURCES)
	$(CXX) $(CXXFLAGS) $(SOURCES) -o $(TARGET)

clean:
	powershell -NoProfile -Command "Remove-Item -Force '$(TARGET)' -ErrorAction SilentlyContinue"
