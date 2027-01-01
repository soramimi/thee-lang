
THEE := _out/bin/thee

main: dirs thee sum100

dirs:
	-mkdir -p _out/bin/

thee:
	cd qmake && qmake6 thee-lang.pro
	cd qmake && make -j8

clean:
	rm -rf _out

sum100:
	$(THEE) theesamples/sum100.thee
