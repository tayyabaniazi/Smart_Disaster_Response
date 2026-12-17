CXX := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -pthread -I.
QT_CFLAGS := $(shell pkg-config --cflags Qt6Widgets Qt6Gui Qt6Core)
QT_LIBS := $(shell pkg-config --libs Qt6Widgets Qt6Gui Qt6Core)

BUILD_DIR := build

COMMON_SRCS := common/logging/event_logger.cpp
INCIDENT_SRCS := \
	incident/incident.cpp \
	incident/incident_manager.cpp \
	incident/scheduler.cpp \
	incident/process_manager.cpp \
	incident/fifo_manager.cpp \
	incident/signal_manager.cpp \
	incident/thread_manager.cpp

FLEET_SRCS := fleet/fleet.cpp

GUI_SRCS := \
	gui/chart_widgets.cpp \
	gui/fleet_panel.cpp \
	gui/main.cpp

COMMON_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(COMMON_SRCS))
INCIDENT_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(INCIDENT_SRCS))
FLEET_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(FLEET_SRCS))
GUI_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.qt.o,$(GUI_SRCS))

.PHONY: all clean test run

all: disaster_gui incident_worker fifo_sender fifo_receiver incident_app

$(BUILD_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/%.qt.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(QT_CFLAGS) -fPIC -c $< -o $@

disaster_gui: $(COMMON_OBJS) $(INCIDENT_OBJS) $(FLEET_OBJS) $(GUI_OBJS)
	$(CXX) $(CXXFLAGS) $^ $(QT_LIBS) -o $@

incident_worker: incident/incident_worker.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

fifo_sender: $(COMMON_OBJS) $(INCIDENT_OBJS) incident/fifo_sender.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

fifo_receiver: incident/fifo_receiver.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

incident_app: $(COMMON_OBJS) $(INCIDENT_OBJS) $(FLEET_OBJS) incident/main.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

tests/test_incident: $(COMMON_OBJS) $(INCIDENT_OBJS) tests/test_incident.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

test: incident_worker tests/test_incident
	./tests/test_incident

run: all
	./disaster_gui

clean:
	rm -rf $(BUILD_DIR) disaster_gui incident_worker fifo_sender fifo_receiver incident_app tests/test_incident tests/tmp_*.txt
