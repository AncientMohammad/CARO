# Generate the platform-specific makefile with:
#   opp_makemake -f --deep -O out -o caro_sim
# Then build with: make

all: makefile
	$(MAKE) -f makefile

makefile:
	opp_makemake -f --deep -O out -o caro_sim

clean:
	-rm -rf out makefile caro_sim
