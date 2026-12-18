.PHONY: all test release clean

all:
	$(MAKE) -C firmware all
	$(MAKE) -C dumper-restorer all

test:
	$(MAKE) -C firmware all test qemu-smoke
	$(MAKE) -C dumper-restorer all test
	$(MAKE) -C hf685x test
	python3 -B -m unittest discover -s web-cps/tests -p 'test_*.py'
	python3 -B web-cps/tests/run.py

release:
	python3 -B tools/release.py

clean:
	$(MAKE) -C firmware clean
	$(MAKE) -C dumper-restorer clean
	rm -rf dist
