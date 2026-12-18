/* Re-enumerate only the PL2303 backing the specified macOS serial node.
 * Do not seize the device or unload drivers. Used before PTT handshake only. */
#include <unistd.h>
#include <CoreFoundation/CFNumber.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/usb/IOUSBLib.h>
#include <IOKit/serial/IOSerialKeys.h>
#include <stdio.h>
#include <string.h>

static int matches(io_registry_entry_t entry, CFStringRef key, const char *port) {
    CFTypeRef path = IORegistryEntryCreateCFProperty(entry, key, NULL, 0);
    char value[1024];
    int found = path && CFGetTypeID(path) == CFStringGetTypeID() &&
        CFStringGetCString(path, value, sizeof value, kCFStringEncodingUTF8) && !strcmp(value, port);
    if (path) CFRelease(path);
    return found;
}

static io_service_t adapter(const char *port) {
    io_iterator_t ports;
    io_service_t service;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching(kIOSerialBSDServiceValue),
                                     &ports) != KERN_SUCCESS) return 0;
    while ((service = IOIteratorNext(ports))) {
        if (matches(service, CFSTR(kIOCalloutDeviceKey), port) ||
            matches(service, CFSTR(kIODialinDeviceKey), port)) break;
        IOObjectRelease(service);
    }
    IOObjectRelease(ports);
    while (service && !IOObjectConformsTo(service, "IOUSBHostDevice")) {
        io_registry_entry_t parent = 0;
        kern_return_t kr = IORegistryEntryGetParentEntry(service, kIOServicePlane, &parent);
        IOObjectRelease(service);
        if (kr != KERN_SUCCESS) return 0;
        service = parent;
    }
    return service;
}

static int property(io_service_t service, CFStringRef key) {
    CFNumberRef number = IORegistryEntryCreateCFProperty(service, key, NULL, 0);
    int value = -1;
    if (number && CFGetTypeID(number) == CFNumberGetTypeID())
        CFNumberGetValue(number, kCFNumberIntType, &value);
    if (number) CFRelease(number);
    return value;
}

static int pl2303(io_service_t usb) {
    return property(usb, CFSTR("idVendor")) == 0x067b && property(usb, CFSTR("idProduct")) == 0x2303;
}

static IOReturn reconnect(io_service_t usb) {
    IOCFPlugInInterface **plugin = NULL;
    SInt32 score = 0;
    IOReturn rc = IOCreatePlugInInterfaceForService(usb, kIOUSBDeviceUserClientTypeID,
                                                    kIOCFPlugInInterfaceID, &plugin, &score);
    if (rc || !plugin) return rc ? rc : kIOReturnUnsupported;
    IOUSBDeviceInterface187 **device = NULL;
    HRESULT result = (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(kIOUSBDeviceInterfaceID187),
                                               (LPVOID *)&device);
    (*plugin)->Release(plugin);
    if (result || !device) return kIOReturnUnsupported;
    rc = (*device)->USBDeviceOpen(device);
    if (!rc) {
        rc = (*device)->USBDeviceReEnumerate(device, 0);
        if (rc) (*device)->USBDeviceClose(device);
    }
    (*device)->Release(device);
    return rc;
}

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    io_service_t usb = adapter(argv[1]);
    uint64_t before = 0;
    if (!usb || !pl2303(usb) || IORegistryEntryGetRegistryEntryID(usb, &before)) {
        fprintf(stderr, "Cannot identify %s as a PL2303 (067b:2303)\n", argv[1]);
        if (usb) IOObjectRelease(usb);
        return 3;
    }
    int location = property(usb, CFSTR("locationID"));
    IOReturn rc = location == -1 ? kIOReturnNotFound : reconnect(usb);
    IOObjectRelease(usb);
    if (rc) {
        fprintf(stderr, "PL2303 USB re-enumeration failed (0x%x)\n", rc);
        return 4;
    }
    for (int i = 0; i < 60; ++i) {
        usleep(100000);
        usb = adapter(argv[1]);
        if (!usb) continue;
        uint64_t after = 0;
        int ready = !IORegistryEntryGetRegistryEntryID(usb, &after) && after != before &&
                    pl2303(usb) && property(usb, CFSTR("locationID")) == location;
        IOObjectRelease(usb);
        if (ready && !access(argv[1], F_OK)) {
            printf("PL2303 at 0x%08x reconnected (0x%llx -> 0x%llx)\n", (unsigned)location,
                   (unsigned long long)before, (unsigned long long)after);
            return 0;
        }
    }
    fprintf(stderr, "Timed out waiting for the same PL2303 port to return\n");
    return 5;
}
