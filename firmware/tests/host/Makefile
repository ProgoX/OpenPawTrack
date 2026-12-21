# SPDX-License-Identifier: Apache-2.0
SRC := ../../tracker/src
CFLAGS := -std=c11 -O1 -Wall -Wextra -Werror -I$(SRC) -I.

test: test_proto test_nmea test_activity test_gps_policy test_energy test_cmd
	./test_proto
	./test_nmea
	./test_activity
	./test_gps_policy
	./test_energy
	./test_cmd

vectors.h: ../../../docs/test-vectors.json gen_vectors_h.py
	python3 gen_vectors_h.py $@

test_proto: test_proto.c vectors.h $(SRC)/proto.c $(SRC)/aes128.c $(SRC)/proto.h $(SRC)/aes128.h
	$(CC) $(CFLAGS) -fsanitize=address,undefined -o $@ test_proto.c $(SRC)/proto.c $(SRC)/aes128.c

test_nmea: test_nmea.c $(SRC)/nmea.c $(SRC)/nmea.h
	$(CC) $(CFLAGS) -fsanitize=address,undefined -o $@ test_nmea.c $(SRC)/nmea.c

test_activity: test_activity.c $(SRC)/activity.c $(SRC)/activity.h
	$(CC) $(CFLAGS) -fsanitize=address,undefined -o $@ test_activity.c $(SRC)/activity.c

test_gps_policy: test_gps_policy.c $(SRC)/gps_policy.c $(SRC)/gps_policy.h
	$(CC) $(CFLAGS) -fsanitize=address,undefined -o $@ test_gps_policy.c $(SRC)/gps_policy.c

test_energy: test_energy.c $(SRC)/energy.c $(SRC)/energy.h
	$(CC) $(CFLAGS) -fsanitize=address,undefined -o $@ test_energy.c $(SRC)/energy.c

test_cmd: test_cmd.c vectors.h $(SRC)/cmd.c $(SRC)/cmd.h $(SRC)/proto.c $(SRC)/aes128.c
	$(CC) $(CFLAGS) -fsanitize=address,undefined -o $@ test_cmd.c $(SRC)/cmd.c $(SRC)/proto.c $(SRC)/aes128.c

clean:
	rm -f test_cmd test_proto test_nmea test_activity test_gps_policy test_energy vectors.h
.PHONY: test clean
