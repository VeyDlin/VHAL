# VHAL as a Zephyr module. Nothing is built unless the application sets CONFIG_VHAL.
if(CONFIG_VHAL)
	if(NOT DEFINED VHAL_CONFIG_DIR)
		message(FATAL_ERROR "VHAL: set VHAL_CONFIG_DIR to the folder of your VHALConfig.h before find_package(Zephyr)")
	endif()

	get_filename_component(vhalRoot "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)

	# The application and the module both see VHALConfig.h, and VHAL's own headers are found by their paths from Periphery and Common.
	zephyr_include_directories(
		${VHAL_CONFIG_DIR}
		${vhalRoot}/Periphery
		${vhalRoot}/Common
	)

	zephyr_library_named(vhal)
	zephyr_library_sources(
		${vhalRoot}/Periphery/System/System.cpp
		${vhalRoot}/Periphery/Adapter/Port/Zephyr/System.cpp
	)
endif()
