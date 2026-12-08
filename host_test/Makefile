CXX ?= g++
SRC = ../src
all: test
test: test_pure.cpp $(SRC)/Validate.cpp $(SRC)/ModbusPdu.cpp
	$(CXX) -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -Istubs -o test_pure test_pure.cpp $(SRC)/Validate.cpp $(SRC)/ModbusPdu.cpp
	./test_pure

NETSRC = $(SRC)/Validate.cpp $(SRC)/ModbusPdu.cpp $(SRC)/SharedState.cpp $(SRC)/Settings.cpp $(SRC)/Log.cpp $(SRC)/ModbusServer.cpp $(SRC)/WebConfig.cpp stubs_impl.cpp
nettest: test_net.cpp $(NETSRC)
	$(CXX) -std=c++17 -Wall -Wextra -fsanitize=address,undefined -g -Istubs -I$(SRC) -o test_net test_net.cpp $(NETSRC)
	./test_net
