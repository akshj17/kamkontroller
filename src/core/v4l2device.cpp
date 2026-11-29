#include "v4l2device.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

namespace kam {
namespace {

std::string errnoText(const char *what)
{
    return std::string(what) + ": " + std::strerror(errno);
}

std::string fromFixed(const uint8_t *text, size_t size)
{
    return std::string(reinterpret_cast<const char *>(text), strnlen(reinterpret_cast<const char *>(text), size));
}

int64_t monotonicNowUs()
{
    timespec ts {};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return int64_t(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
}

} // namespace

std::string fourccToString(uint32_t fourcc)
{
    std::string s;
    for (int i = 0; i < 4; ++i) {
        const char c = char((fourcc >> (8 * i)) & 0xFF);
        s += (c >= 32 && c < 127) ? c : '?';
    }
    if (fourcc & (1u << 31))
        s += "-BE";
    while (!s.empty() && s.back() == ' ')
        s.pop_back();
    return s;
}

bool isSupportedPixelFormat(uint32_t fourcc)
{
    switch (fourcc) {
    case V4L2_PIX_FMT_YUYV:
    case V4L2_PIX_FMT_UYVY:
    case V4L2_PIX_FMT_MJPEG:
    case V4L2_PIX_FMT_JPEG:
    case V4L2_PIX_FMT_NV12:
    case V4L2_PIX_FMT_NV21:
    case V4L2_PIX_FMT_YUV420:
    case V4L2_PIX_FMT_RGB24:
    case V4L2_PIX_FMT_BGR24:
    case V4L2_PIX_FMT_GREY:
        return true;
    default:
        return false;
    }
}

bool Control::readOnly() const
{
    return flags & (V4L2_CTRL_FLAG_READ_ONLY | V4L2_CTRL_FLAG_GRABBED);
}

bool Control::inactive() const
{
    return flags & (V4L2_CTRL_FLAG_INACTIVE | V4L2_CTRL_FLAG_DISABLED);
}

bool Control::writable() const
{
    return !readOnly() && !inactive() && !(flags & V4L2_CTRL_FLAG_DISABLED);
}

std::vector<DeviceInfo> enumerateDevices()
{
    std::vector<DeviceInfo> devices;
    DIR *dir = opendir("/sys/class/video4linux");
    if (!dir)
        return devices;
    std::vector<std::string> names;
    while (dirent *entry = readdir(dir)) {
        if (std::strncmp(entry->d_name, "video", 5) == 0)
            names.emplace_back(entry->d_name);
    }
    closedir(dir);
    std::sort(names.begin(), names.end(), [](const std::string &a, const std::string &b) {
        return std::stoi(a.substr(5)) < std::stoi(b.substr(5));
    });

    for (const std::string &name : names) {
        const std::string path = "/dev/" + name;
        const int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        v4l2_capability cap {};
        if (ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0) {
            const uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
            if ((caps & V4L2_CAP_VIDEO_CAPTURE) && (caps & V4L2_CAP_STREAMING)) {
                DeviceInfo info;
                info.path = path;
                info.card = fromFixed(cap.card, sizeof cap.card);
                info.busInfo = fromFixed(cap.bus_info, sizeof cap.bus_info);
                info.driver = fromFixed(cap.driver, sizeof cap.driver);
                devices.push_back(std::move(info));
            }
        }
        ::close(fd);
    }
    return devices;
}

V4l2Device::~V4l2Device()
{
    close();
}

int V4l2Device::xioctl(unsigned long request, void *arg) const
{
    int r;
    do {
        r = ioctl(m_fd, request, arg);
    } while (r == -1 && errno == EINTR);
    return r;
}

bool V4l2Device::open(const std::string &path, std::string *error)
{
    close();
    m_fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (m_fd < 0) {
        if (error) {
            *error = errnoText(("open " + path).c_str());
            if (errno == EACCES)
                *error += " (is your user in the 'video' group?)";
        }
        return false;
    }
    v4l2_capability cap {};
    if (xioctl(VIDIOC_QUERYCAP, &cap) < 0) {
        if (error)
            *error = errnoText("VIDIOC_QUERYCAP");
        close();
        return false;
    }
    const uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
    if (!(caps & V4L2_CAP_VIDEO_CAPTURE) || !(caps & V4L2_CAP_STREAMING)) {
        if (error)
            *error = path + " is not a streaming video capture device";
        close();
        return false;
    }
    m_info.path = path;
    m_info.card = fromFixed(cap.card, sizeof cap.card);
    m_info.busInfo = fromFixed(cap.bus_info, sizeof cap.bus_info);
    m_info.driver = fromFixed(cap.driver, sizeof cap.driver);
    return true;
}

void V4l2Device::close()
{
    if (m_fd < 0)
        return;
    stopStreaming();
    ::close(m_fd);
    m_fd = -1;
}

std::vector<PixelFormat> V4l2Device::enumerateFormats() const
{
    std::vector<PixelFormat> formats;
    for (uint32_t i = 0;; ++i) {
        v4l2_fmtdesc desc {};
        desc.index = i;
        desc.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        if (xioctl(VIDIOC_ENUM_FMT, &desc) < 0)
            break;
        PixelFormat format;
        format.fourcc = desc.pixelformat;
        format.description = fromFixed(desc.description, sizeof desc.description);
        format.compressed = desc.flags & V4L2_FMT_FLAG_COMPRESSED;
        format.supported = isSupportedPixelFormat(desc.pixelformat);

        for (uint32_t s = 0;; ++s) {
            v4l2_frmsizeenum size {};
            size.index = s;
            size.pixel_format = desc.pixelformat;
            if (xioctl(VIDIOC_ENUM_FRAMESIZES, &size) < 0)
                break;
            std::vector<std::pair<uint32_t, uint32_t>> dims;
            if (size.type == V4L2_FRMSIZE_TYPE_DISCRETE) {
                dims.emplace_back(size.discrete.width, size.discrete.height);
            } else {
                // Stepwise/continuous: offer the maximum plus common sizes that the driver can
                // represent exactly (inside the range and on the step grid).
                const auto &sw = size.stepwise;
                const uint32_t stepW = sw.step_width ? sw.step_width : 1;
                const uint32_t stepH = sw.step_height ? sw.step_height : 1;
                dims.emplace_back(sw.max_width, sw.max_height);
                static const uint32_t common[][2] = {{3840, 2160}, {2560, 1440}, {1920, 1080}, {1600, 1200},
                                                     {1280, 720},  {1024, 768},  {800, 600},   {640, 480},
                                                     {320, 240}};
                for (const auto &c : common) {
                    if (c[0] >= sw.min_width && c[0] < sw.max_width && c[1] >= sw.min_height && c[1] <= sw.max_height
                        && (c[0] - sw.min_width) % stepW == 0 && (c[1] - sw.min_height) % stepH == 0)
                        dims.emplace_back(c[0], c[1]);
                }
            }
            for (const auto &[w, h] : dims) {
                FrameSize frameSize;
                frameSize.width = w;
                frameSize.height = h;
                for (uint32_t k = 0;; ++k) {
                    v4l2_frmivalenum ival {};
                    ival.index = k;
                    ival.pixel_format = desc.pixelformat;
                    ival.width = w;
                    ival.height = h;
                    if (xioctl(VIDIOC_ENUM_FRAMEINTERVALS, &ival) < 0)
                        break;
                    if (ival.type == V4L2_FRMIVAL_TYPE_DISCRETE) {
                        frameSize.intervals.push_back({ival.discrete.numerator, ival.discrete.denominator});
                    } else {
                        frameSize.intervals.push_back({ival.stepwise.min.numerator, ival.stepwise.min.denominator});
                        break;
                    }
                }
                std::sort(frameSize.intervals.begin(), frameSize.intervals.end(),
                          [](const Fraction &a, const Fraction &b) { return a.fps() > b.fps(); });
                format.sizes.push_back(std::move(frameSize));
            }
            if (size.type != V4L2_FRMSIZE_TYPE_DISCRETE)
                break;
        }
        std::sort(format.sizes.begin(), format.sizes.end(), [](const FrameSize &a, const FrameSize &b) {
            return uint64_t(a.width) * a.height > uint64_t(b.width) * b.height;
        });
        formats.push_back(std::move(format));
    }
    return formats;
}

bool V4l2Device::setFormat(uint32_t fourcc, uint32_t width, uint32_t height, Fraction interval,
                           NegotiatedFormat *result, std::string *error)
{
    v4l2_format fmt {};
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    fmt.fmt.pix.pixelformat = fourcc;
    fmt.fmt.pix.width = width;
    fmt.fmt.pix.height = height;
    fmt.fmt.pix.field = V4L2_FIELD_NONE;
    if (xioctl(VIDIOC_S_FMT, &fmt) < 0) {
        if (error)
            *error = errnoText("VIDIOC_S_FMT");
        return false;
    }

    NegotiatedFormat out;
    out.fourcc = fmt.fmt.pix.pixelformat;
    out.width = fmt.fmt.pix.width;
    out.height = fmt.fmt.pix.height;
    out.bytesPerLine = fmt.fmt.pix.bytesperline;
    out.sizeImage = fmt.fmt.pix.sizeimage;
    uint32_t bpp = 0; // bytes per pixel of the first plane for uncompressed formats
    switch (out.fourcc) {
    case V4L2_PIX_FMT_YUYV:
    case V4L2_PIX_FMT_UYVY: bpp = 2; break;
    case V4L2_PIX_FMT_RGB24:
    case V4L2_PIX_FMT_BGR24: bpp = 3; break;
    case V4L2_PIX_FMT_NV12:
    case V4L2_PIX_FMT_NV21:
    case V4L2_PIX_FMT_YUV420:
    case V4L2_PIX_FMT_GREY: bpp = 1; break;
    default: break;
    }
    if (bpp && out.bytesPerLine < out.width * bpp)
        out.bytesPerLine = out.width * bpp; // driver left it unset or reported nonsense

    if (!isSupportedPixelFormat(out.fourcc)) {
        if (error)
            *error = "driver selected unsupported pixel format " + fourccToString(out.fourcc);
        return false;
    }

    v4l2_streamparm parm {};
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (interval.num && interval.den) {
        parm.parm.capture.timeperframe.numerator = interval.num;
        parm.parm.capture.timeperframe.denominator = interval.den;
        xioctl(VIDIOC_S_PARM, &parm); // best effort; not all drivers support it
    }
    std::memset(&parm, 0, sizeof parm);
    parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(VIDIOC_G_PARM, &parm) == 0 && parm.parm.capture.timeperframe.denominator)
        out.interval = {parm.parm.capture.timeperframe.numerator, parm.parm.capture.timeperframe.denominator};
    else
        out.interval = interval;

    if (result)
        *result = out;
    return true;
}

bool V4l2Device::startStreaming(unsigned bufferCount, std::string *error)
{
    v4l2_requestbuffers req {};
    req.count = bufferCount;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    req.memory = V4L2_MEMORY_MMAP;
    if (xioctl(VIDIOC_REQBUFS, &req) < 0) {
        if (error) {
            *error = errnoText("VIDIOC_REQBUFS");
            if (errno == EBUSY)
                *error += " (camera is in use by another application)";
        }
        return false;
    }
    if (req.count < 2) {
        if (error)
            *error = "driver granted fewer than 2 capture buffers";
        releaseBuffers();
        return false;
    }

    m_buffers.resize(req.count);
    for (uint32_t i = 0; i < req.count; ++i) {
        v4l2_buffer buf {};
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;
        if (xioctl(VIDIOC_QUERYBUF, &buf) < 0) {
            if (error)
                *error = errnoText("VIDIOC_QUERYBUF");
            releaseBuffers();
            return false;
        }
        void *start = mmap(nullptr, buf.length, PROT_READ | PROT_WRITE, MAP_SHARED, m_fd, buf.m.offset);
        if (start == MAP_FAILED) {
            if (error)
                *error = errnoText("mmap");
            releaseBuffers();
            return false;
        }
        m_buffers[i] = {start, buf.length};
        if (xioctl(VIDIOC_QBUF, &buf) < 0) {
            if (error)
                *error = errnoText("VIDIOC_QBUF");
            releaseBuffers();
            return false;
        }
    }

    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(VIDIOC_STREAMON, &type) < 0) {
        if (error) {
            *error = errnoText("VIDIOC_STREAMON");
            if (errno == ENOSPC)
                *error += " (not enough USB bandwidth; try a lower resolution or MJPEG)";
        }
        releaseBuffers();
        return false;
    }
    m_streaming = true;
    return true;
}

V4l2Device::DequeueResult V4l2Device::dequeue(int timeoutMs, Buffer *buffer, std::string *error)
{
    pollfd pfd {m_fd, POLLIN, 0};
    int r;
    do {
        r = poll(&pfd, 1, timeoutMs);
    } while (r < 0 && errno == EINTR);
    if (r < 0) {
        if (error)
            *error = errnoText("poll");
        return DequeueResult::Error;
    }
    if (r == 0)
        return DequeueResult::Timeout;
    if (pfd.revents & (POLLHUP | POLLNVAL)) {
        if (error)
            *error = "camera disconnected";
        return DequeueResult::Gone;
    }

    v4l2_buffer buf {};
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    if (xioctl(VIDIOC_DQBUF, &buf) < 0) {
        if (errno == EAGAIN && !(pfd.revents & POLLERR))
            return DequeueResult::Timeout;
        // ENODEV: unplugged. EIO / POLLERR: the driver marked the queue as failed, which UVC
        // does right before the device disappears; either way this stream cannot continue.
        const bool gone = errno == ENODEV || errno == EIO || (pfd.revents & POLLERR);
        if (error)
            *error = gone ? std::string("camera disconnected or stopped responding") : errnoText("VIDIOC_DQBUF");
        return gone ? DequeueResult::Gone : DequeueResult::Error;
    }

    buffer->index = int(buf.index);
    buffer->data = static_cast<const uint8_t *>(m_buffers[buf.index].start);
    buffer->bytesUsed = buf.bytesused;
    buffer->sequence = buf.sequence;
    buffer->error = buf.flags & V4L2_BUF_FLAG_ERROR;
    if ((buf.flags & V4L2_BUF_FLAG_TIMESTAMP_MASK) == V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC
        && (buf.timestamp.tv_sec || buf.timestamp.tv_usec))
        buffer->timestampUs = int64_t(buf.timestamp.tv_sec) * 1000000 + buf.timestamp.tv_usec;
    else
        buffer->timestampUs = monotonicNowUs();
    return DequeueResult::Ok;
}

bool V4l2Device::requeue(int index, std::string *error)
{
    v4l2_buffer buf {};
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;
    buf.index = uint32_t(index);
    if (xioctl(VIDIOC_QBUF, &buf) < 0) {
        if (error)
            *error = errnoText("VIDIOC_QBUF");
        return false;
    }
    return true;
}

void V4l2Device::stopStreaming()
{
    if (m_streaming) {
        int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        xioctl(VIDIOC_STREAMOFF, &type);
        m_streaming = false;
    }
    releaseBuffers();
}

void V4l2Device::releaseBuffers()
{
    for (const Mapping &m : m_buffers) {
        if (m.start && m.start != MAP_FAILED)
            munmap(m.start, m.length);
    }
    const bool hadBuffers = !m_buffers.empty();
    m_buffers.clear();
    if (hadBuffers && m_fd >= 0) {
        v4l2_requestbuffers req {};
        req.count = 0;
        req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        req.memory = V4L2_MEMORY_MMAP;
        xioctl(VIDIOC_REQBUFS, &req);
    }
}

bool V4l2Device::queryControl(uint32_t id, Control *control) const
{
    v4l2_query_ext_ctrl q {};
    q.id = id;
    if (xioctl(VIDIOC_QUERY_EXT_CTRL, &q) < 0)
        return false;
    control->id = q.id;
    control->type = q.type;
    control->name = fromFixed(reinterpret_cast<const uint8_t *>(q.name), sizeof q.name);
    control->minimum = q.minimum;
    control->maximum = q.maximum;
    control->step = q.step ? q.step : 1;
    control->defaultValue = q.default_value;
    control->flags = q.flags;
    control->value = q.default_value;

    if (q.type == V4L2_CTRL_TYPE_CTRL_CLASS || (q.flags & V4L2_CTRL_FLAG_WRITE_ONLY)
        || q.type == V4L2_CTRL_TYPE_BUTTON || (q.flags & V4L2_CTRL_FLAG_HAS_PAYLOAD))
        return true;

    v4l2_ext_control ctrl {};
    ctrl.id = q.id;
    v4l2_ext_controls ctrls {};
    ctrls.which = V4L2_CTRL_WHICH_CUR_VAL;
    ctrls.count = 1;
    ctrls.controls = &ctrl;
    if (xioctl(VIDIOC_G_EXT_CTRLS, &ctrls) == 0)
        control->value = (q.type == V4L2_CTRL_TYPE_INTEGER64) ? ctrl.value64 : ctrl.value;
    return true;
}

std::vector<Control> V4l2Device::queryControls() const
{
    std::vector<Control> controls;
    std::string category = "Controls";
    uint32_t id = V4L2_CTRL_FLAG_NEXT_CTRL;
    while (true) {
        Control c;
        if (!queryControl(id, &c))
            break;
        id = c.id | V4L2_CTRL_FLAG_NEXT_CTRL;
        if (c.type == V4L2_CTRL_TYPE_CTRL_CLASS) {
            category = c.name;
            continue;
        }
        if (c.flags & (V4L2_CTRL_FLAG_DISABLED | V4L2_CTRL_FLAG_HAS_PAYLOAD))
            continue; // compound/string controls are not exposed in the UI
        c.category = category;
        if (c.type == V4L2_CTRL_TYPE_MENU || c.type == V4L2_CTRL_TYPE_INTEGER_MENU) {
            for (int64_t i = c.minimum; i <= c.maximum; ++i) {
                v4l2_querymenu m {};
                m.id = c.id;
                m.index = uint32_t(i);
                if (xioctl(VIDIOC_QUERYMENU, &m) < 0)
                    continue; // gaps are allowed
                ControlMenuItem item;
                item.index = m.index;
                if (c.type == V4L2_CTRL_TYPE_MENU)
                    item.name = fromFixed(m.name, sizeof m.name);
                else {
                    item.value = m.value;
                    item.name = std::to_string(m.value);
                }
                c.menu.push_back(std::move(item));
            }
        }
        controls.push_back(std::move(c));
    }
    return controls;
}

bool V4l2Device::setControl(uint32_t id, int64_t value, std::string *error)
{
    Control info;
    const bool known = queryControl(id, &info);
    v4l2_ext_control ctrl {};
    ctrl.id = id;
    if (known && info.type == V4L2_CTRL_TYPE_INTEGER64)
        ctrl.value64 = value;
    else
        ctrl.value = int32_t(value);
    v4l2_ext_controls ctrls {};
    ctrls.which = V4L2_CTRL_WHICH_CUR_VAL;
    ctrls.count = 1;
    ctrls.controls = &ctrl;
    if (xioctl(VIDIOC_S_EXT_CTRLS, &ctrls) < 0) {
        if (error) {
            *error = std::strerror(errno);
            if (errno == EACCES)
                *error += " (control is read-only or inactive)";
            else if (errno == EBUSY)
                *error += " (control is temporarily locked by the driver)";
        }
        return false;
    }
    return true;
}

bool V4l2Device::subscribeControlEvents()
{
    v4l2_event_subscription sub {};
    sub.type = V4L2_EVENT_CTRL;
    sub.id = 0; // all controls
    if (xioctl(VIDIOC_SUBSCRIBE_EVENT, &sub) == 0)
        return true;
    // Some drivers require per-control subscription.
    bool any = false;
    for (const Control &c : queryControls()) {
        v4l2_event_subscription s {};
        s.type = V4L2_EVENT_CTRL;
        s.id = c.id;
        any |= xioctl(VIDIOC_SUBSCRIBE_EVENT, &s) == 0;
    }
    return any;
}

std::vector<uint32_t> V4l2Device::readControlEvents(bool *gone)
{
    std::vector<uint32_t> ids;
    if (gone)
        *gone = false;
    while (true) {
        v4l2_event ev {};
        if (xioctl(VIDIOC_DQEVENT, &ev) < 0) {
            if (gone && errno == ENODEV)
                *gone = true;
            break;
        }
        if (ev.type == V4L2_EVENT_CTRL)
            ids.push_back(ev.id);
        if (ev.pending == 0)
            break;
    }
    return ids;
}

} // namespace kam
