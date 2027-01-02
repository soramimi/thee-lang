
THEE := _out/bin/thee

main: dirs thee sum100

dirs:
	-mkdir -p _out/bin/

thee:
	cd qmake && qmake6 thee-lang.pro
	cd qmake && make -j8

clean:
	rm -rf _out

install:
	install -m 755 $(THEE) ~/.local/bin/

sum100:
	$(THEE) theesamples/mandelbrot.thee
