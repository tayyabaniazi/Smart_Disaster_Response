CXX := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -pthread -I.
# -MMD -MP: record which headers each object includes, so editing a header
# rebuilds every object that uses it (prevents stale class layouts).
DEPFLAGS := -MMD -MP
QT_CFLAGS := $(shell pkg-config --cflags Qt6Widgets Qt6Gui Qt6Core Qt6Network Qt6Sql)
QT_LIBS := $(shell pkg-config --libs Qt6Widgets Qt6Gui Qt6Core Qt6Network Qt6Sql)

BUILD_DIR := build

COMMON_QT_SRCS := \
	common/logging/event_logger.cpp \
	common/config/env_config.cpp \
	common/database/eoc_database.cpp

INCIDENT_SRCS := \
	incident/incident.cpp \
	incident/incident_manager.cpp \
	incident/scheduler.cpp \
	incident/process_manager.cpp \
	incident/fifo_manager.cpp \
	incident/signal_manager.cpp \
	incident/thread_manager.cpp \
	incident/resource_status_receiver.cpp

AI_SRCS := ai/incident_intelligence.cpp
INTEL_SRCS := integrations/external_data_service.cpp

FLEET_SRCS := \
	fleet/fleet.cpp \
	fleet/round_robin.cpp \
	fleet/sjf.cpp \
	fleet/dispatch_manager.cpp

PLATFORM_SRCS := \
	resources/banker.cpp \
	resources/manager.cpp \
	security/auth_manager.cpp \
	notifications/notification_center.cpp \
	coordination/agency_coordinator.cpp \
	copilot/emergency_copilot.cpp

GUI_SRCS := \
	gui/resource_panel.cpp \
	gui/resource_runtime_panel.cpp \
	gui/chart_widgets.cpp \
	gui/fleet_panel.cpp \
	gui/ai_intelligence_panel.cpp \
	gui/live_intel_panel.cpp \
	gui/command_map_panel.cpp \
	gui/copilot_panel.cpp \
	gui/coordination_panel.cpp \
	gui/notifications_panel.cpp \
	gui/auth_admin_panel.cpp \
	gui/main.cpp

# Module 3 OS runtime (plain C++17 + pthreads, no Qt)
RESOURCE_OS_SRCS := \
	resources/banker.cpp \
	resources/worker_runner.cpp \
	resources/resource_signals.cpp \
	resources/resource_runtime.cpp \
	resources/manager_link.cpp \
	resources/experiment.cpp
RESOURCE_OS_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(RESOURCE_OS_SRCS))

COMMON_QT_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.qt.o,$(COMMON_QT_SRCS))
INCIDENT_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(INCIDENT_SRCS))
AI_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.qt.o,$(AI_SRCS))
INTEL_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.qt.o,$(INTEL_SRCS))
FLEET_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(FLEET_SRCS))
PLATFORM_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.qt.o,$(PLATFORM_SRCS))
GUI_OBJS := $(patsubst %.cpp,$(BUILD_DIR)/%.qt.o,$(GUI_SRCS))

.PHONY: all clean test run

all: disaster_gui incident_worker fifo_sender fifo_receiver fleet_dispatcher incident_app allocation_worker resource_manager

$(BUILD_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c $< -o $@

$(BUILD_DIR)/%.qt.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) $(QT_CFLAGS) -fPIC -c $< -o $@

disaster_gui: $(BUILD_DIR)/resources/manager_link.o $(COMMON_QT_OBJS) $(INCIDENT_OBJS) $(AI_OBJS) $(INTEL_OBJS) $(FLEET_OBJS) $(PLATFORM_OBJS) $(GUI_OBJS)
	$(CXX) $(CXXFLAGS) $^ $(QT_LIBS) -o $@

allocation_worker: $(BUILD_DIR)/resources/banker.o resources/allocation_worker.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

resource_manager: $(RESOURCE_OS_OBJS) resources/resource_daemon.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

tests/test_resource_runtime: $(RESOURCE_OS_OBJS) tests/test_resource_runtime.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

tests/test_module_links: $(BUILD_DIR)/common/logging/event_logger.o $(INCIDENT_OBJS) $(FLEET_OBJS) $(RESOURCE_OS_OBJS) tests/test_module_links.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

incident_worker: incident/incident_worker.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

fifo_sender: $(BUILD_DIR)/common/logging/event_logger.o $(INCIDENT_OBJS) incident/fifo_sender.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

fifo_receiver: incident/fifo_receiver.cpp
	$(CXX) $(CXXFLAGS) $< -o $@

fleet_dispatcher: $(BUILD_DIR)/common/logging/event_logger.o $(INCIDENT_OBJS) $(FLEET_OBJS) fleet/fleet_receiver.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

incident_app: $(BUILD_DIR)/common/logging/event_logger.o $(INCIDENT_OBJS) $(FLEET_OBJS) incident/main.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

tests/test_incident: $(BUILD_DIR)/common/logging/event_logger.o $(INCIDENT_OBJS) tests/test_incident.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

tests/test_fleet: $(BUILD_DIR)/common/logging/event_logger.o $(INCIDENT_OBJS) $(FLEET_OBJS) tests/test_fleet.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

tests/test_integration: $(BUILD_DIR)/common/logging/event_logger.o $(INCIDENT_OBJS) $(FLEET_OBJS) tests/test_integration.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

tests/test_ai_and_intel: $(COMMON_QT_OBJS) $(INCIDENT_OBJS) $(AI_OBJS) $(INTEL_OBJS) $(FLEET_OBJS) tests/test_ai_and_intel.cpp
	$(CXX) $(CXXFLAGS) $(QT_CFLAGS) $^ $(QT_LIBS) -o $@

tests/test_natasha_platform: $(BUILD_DIR)/common/logging/event_logger.o $(INCIDENT_OBJS) $(FLEET_OBJS) $(PLATFORM_OBJS) tests/test_natasha_platform.cpp
	$(CXX) $(CXXFLAGS) $(QT_CFLAGS) $^ $(QT_LIBS) -o $@

tests/test_eoc_workflows: $(COMMON_QT_OBJS) $(INCIDENT_OBJS) $(AI_OBJS) $(INTEL_OBJS) $(FLEET_OBJS) $(PLATFORM_OBJS) tests/test_eoc_workflows.cpp
	$(CXX) $(CXXFLAGS) $(QT_CFLAGS) $^ $(QT_LIBS) -o $@

tests/test_banker: $(BUILD_DIR)/resources/banker.qt.o tests/test_banker.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

tests/test_resources: $(COMMON_QT_OBJS) $(INCIDENT_OBJS) $(AI_OBJS) $(INTEL_OBJS) $(FLEET_OBJS) $(PLATFORM_OBJS) $(BUILD_DIR)/gui/command_map_panel.qt.o tests/test_resources.cpp
	$(CXX) $(CXXFLAGS) $(QT_CFLAGS) $^ $(QT_LIBS) -o $@

tests/test_resource_gui: $(COMMON_QT_OBJS) $(INCIDENT_OBJS) $(FLEET_OBJS) $(PLATFORM_OBJS) $(BUILD_DIR)/gui/resource_panel.qt.o $(BUILD_DIR)/gui/resource_runtime_panel.qt.o $(BUILD_DIR)/resources/manager_link.o tests/test_resource_gui.cpp
	$(CXX) $(CXXFLAGS) $(QT_CFLAGS) $^ $(QT_LIBS) -o $@

test: allocation_worker resource_manager tests/test_resource_runtime tests/test_module_links tests/test_resource_gui tests/test_banker tests/test_resources incident_worker tests/test_incident tests/test_fleet tests/test_integration tests/test_ai_and_intel tests/test_natasha_platform tests/test_eoc_workflows
	./tests/test_incident
	./tests/test_fleet
	./tests/test_integration
	./tests/test_ai_and_intel
	./tests/test_natasha_platform
	./tests/test_eoc_workflows
	./tests/test_banker
	./tests/test_resource_runtime
	./tests/test_module_links
	./tests/test_resources
	QT_QPA_PLATFORM=offscreen timeout 45 ./tests/test_resource_gui

run: all
	./disaster_gui

clean:
	rm -rf $(BUILD_DIR) disaster_gui incident_worker fifo_sender fifo_receiver fleet_dispatcher incident_app allocation_worker resource_manager \
	       tests/test_incident tests/test_fleet tests/test_integration tests/test_ai_and_intel tests/test_natasha_platform tests/test_eoc_workflows \
	       tests/test_banker tests/test_resources tests/test_resource_gui tests/test_resource_runtime tests/test_module_links tests/tmp_*.txt tests/tmp_*.db*

-include $(shell find $(BUILD_DIR) -name '*.d' 2>/dev/null)
