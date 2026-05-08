#
# Makefile for non-Microsoft compilers
# Tested on Linux & macOS (Clang)
#

include ../Makefile.config

CXXFLAGS += -w -O3 

###############################################################
# Add your applications here
###############################################################

DEMOS = \
    R1_benchmark \
	R2_benchmark \
	R3_benchmark \
	R4_benchmark \
   

###############################################################
# Default build
###############################################################

all: $(DEMOS)

###############################################################
# Build friendster_benchmark
###############################################################
R1_benchmark: test-flow08434M.cpp $(CSNAP)/Snap.o
	$(CC) -Wall $(CXXFLAGS) -o $@ test-flow08434M.cpp $(CSNAP)/Snap.o \
	    -I$(CSNAP) -I$(CGLIB) $(LDFLAGS) $(LIBS)

R2_benchmark: test-flow19378.cpp $(CSNAP)/Snap.o
	$(CC) -Wall $(CXXFLAGS) -o $@ test-flow19378.cpp $(CSNAP)/Snap.o \
	    -I$(CSNAP) -I$(CGLIB) $(LDFLAGS) $(LIBS)

R3_benchmark: test-flow98874.cpp $(CSNAP)/Snap.o
	$(CC) -Wall $(CXXFLAGS) -o $@ test-flow98874.cpp $(CSNAP)/Snap.o \
	    -I$(CSNAP) -I$(CGLIB) $(LDFLAGS) $(LIBS)

R4_benchmark: test-flow128937.cpp $(CSNAP)/Snap.o
	$(CC) -Wall $(CXXFLAGS) -o $@ test-flow128937.cpp $(CSNAP)/Snap.o \
	    -I$(CSNAP) -I$(CGLIB) $(LDFLAGS) $(LIBS)
###############################################################
# Build Snap core if needed
###############################################################

$(CSNAP)/Snap.o:
	$(MAKE) -C $(CSNAP)

###############################################################
# Cleaning
###############################################################

clean:
	rm -f *.o $(DEMOS) *.exe
	rm -rf Debug Release
	rm -rf *.Err demo*.dat friendster_benchmark patent_benchmark
