#include "v4l2device.h"

#include <QMediaDevices>
#include <QByteArray>

namespace kam {

std::string fourccToString(uint32_t fourcc)
{
    char value[5] = {0, 0, 0, 0, 0};
    for (int i = 0; i < 4; ++i)
        value[i] = char((fourcc >> (8 * i)) & 0xff);
    return value;
}

bool isSupportedPixelFormat(uint32_t)
{
    return true;
}

std::vector<DeviceInfo> enumerateDevices()
{
    std::vector<DeviceInfo> devices;
    for (const QCameraDevice &camera : QMediaDevices::videoInputs()) {
        DeviceInfo info;
        info.path = QString::fromLatin1(camera.id().toHex()).toStdString();
        info.card = camera.description().toStdString();
        info.busInfo = QString::fromLatin1(camera.id().toBase64(QByteArray::Base64UrlEncoding)).toStdString();
        info.driver = "Qt Multimedia";
        devices.push_back(std::move(info));
    }
    return devices;
}

V4l2Device::~V4l2Device() = default;

int V4l2Device::xioctl(unsigned long, void *) const { return -1; }
bool V4l2Device::open(const std::string &, std::string *error)
{
    if (error)
        *error = "Direct V4L2 access is unavailable outside Linux";
    return false;
}
void V4l2Device::close() { m_fd = -1; m_streaming = false; m_buffers.clear(); }
std::vector<PixelFormat> V4l2Device::enumerateFormats() const { return {}; }
bool V4l2Device::setFormat(uint32_t, uint32_t, uint32_t, Fraction, NegotiatedFormat *, std::string *error)
{
    if (error)
        *error = "V4L2 format negotiation is unavailable on this platform";
    return false;
}
bool V4l2Device::startStreaming(unsigned, std::string *error)
{
    if (error)
        *error = "V4L2 streaming is unavailable on this platform";
    return false;
}
V4l2Device::DequeueResult V4l2Device::dequeue(int, Buffer *, std::string *error)
{
    if (error)
        *error = "V4L2 streaming is unavailable on this platform";
    return DequeueResult::Error;
}
bool V4l2Device::requeue(int, std::string *) { return false; }
void V4l2Device::stopStreaming() { m_streaming = false; }
void V4l2Device::releaseBuffers() { m_buffers.clear(); }
std::vector<Control> V4l2Device::queryControls() const { return {}; }
bool V4l2Device::queryControl(uint32_t, Control *) const { return false; }
bool V4l2Device::setControl(uint32_t, int64_t, std::string *error)
{
    if (error)
        *error = "Camera controls are not available on this platform";
    return false;
}
bool V4l2Device::subscribeControlEvents() { return false; }
std::vector<uint32_t> V4l2Device::readControlEvents(bool *gone)
{
    if (gone)
        *gone = false;
    return {};
}

} // namespace kam
