# SPDX-License-Identifier: Apache-2.0
SRC := ../../tracker/src
CFLAGS := -std=c11 -O1 -Wall -Wextra -Werror -I$(SRC) -I.

test: test_proto test_nmea
	./test_proto
	./test_nmea

vectors.h: ../../../docs/test-vectors.json gen_vectors_h.py
	python3 gen_vectors_h.py $@

test_proto: test_proto.c vectors.h $(SRC)/proto.c $(SRC)/aes128.c $(SRC)/proto.h $(SRC)/aes128.h
	$(CC) $(CFLAGS) -fsanitize=address,undefined -o $@ test_proto.c $(SRC)/proto.c $(SRC)/aes128.c

test_nmea: test_nmea.c $(SRC)/nmea.c $(SRC)/nmea.h
	$(CC) $(CFLAGS) -fsanitize=address,undefined -o $@ test_nmea.c $(SRC)/nmea.c

clean:
	rm -f test_proto test_nmea vectors.h
.PHONY: test clean
