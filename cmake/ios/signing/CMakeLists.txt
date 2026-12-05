# A stand-in app with the game's bundle ID and entitlements, only for Xcode's automatic
# signing (tools/ios_setup.py --device). The game itself is built with Ninja (the ios-arm64
# preset); Xcode builds this one with -allowProvisioningUpdates, which makes the development
# provisioning profile on the player's own team. Its profile and entitlements then sign D3.app.
cmake_minimum_required(VERSION 3.24)
project(D3Signing LANGUAGES C)

set(D3_IOS_TEAM "" CACHE STRING "Apple development team ID")
set(D3_IOS_BUNDLE_ID "com.nsd3recomp.game" CACHE STRING "the game's bundle ID")
# The game reserves large heaps as on the Switch, hence the Increased Memory Limit; Extended
# Virtual Addressing is for paid teams.
option(D3_IOS_INCREASED_MEMORY "the Increased Memory Limit entitlement" ON)
option(D3_IOS_EXTENDED_VA "the Extended Virtual Addressing entitlement (paid teams)" OFF)

set(_lines "")
if(D3_IOS_INCREASED_MEMORY)
    string(APPEND _lines "\t<key>com.apple.developer.kernel.increased-memory-limit</key>\n\t<true/>\n")
endif()
if(D3_IOS_EXTENDED_VA)
    string(APPEND _lines "\t<key>com.apple.developer.kernel.extended-virtual-addressing</key>\n\t<true/>\n")
endif()
file(WRITE "${CMAKE_BINARY_DIR}/D3.entitlements"
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
    "<plist version=\"1.0\">\n<dict>\n${_lines}</dict>\n</plist>\n")
file(WRITE "${CMAKE_BINARY_DIR}/stub.c" "int main(void) { return 0; }\n")

add_executable(D3 MACOSX_BUNDLE "${CMAKE_BINARY_DIR}/stub.c")
set_target_properties(D3 PROPERTIES
    MACOSX_BUNDLE_GUI_IDENTIFIER "${D3_IOS_BUNDLE_ID}"
    MACOSX_BUNDLE_BUNDLE_NAME "Diablo III"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${D3_IOS_BUNDLE_ID}"
    XCODE_ATTRIBUTE_CODE_SIGN_STYLE "Automatic"
    XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "Apple Development"
    XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${D3_IOS_TEAM}"
    XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_BINARY_DIR}/D3.entitlements"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "17.0")
