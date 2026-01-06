///////////////////////////////////////////////////////////
/// Copyright 2019 Alexy Pellegrini
///
/// Permission is hereby granted, free of charge,
/// to any person obtaining a copy of this software
/// and associated documentation files (the "Software"),
/// to deal in the Software without restriction,
/// including without limitation the rights to use,
/// copy, modify, merge, publish, distribute, sublicense,
/// and/or sell copies of the Software, and to permit
/// persons to whom the Software is furnished to do so,
/// subject to the following conditions:
///
/// The above copyright notice and this permission notice
/// shall be included in all copies or substantial portions
/// of the Software.
///
/// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF
/// ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED
/// TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
/// PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT
/// SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR
/// ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
/// ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
/// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE
/// OR OTHER DEALINGS IN THE SOFTWARE.
///////////////////////////////////////////////////////////

#ifndef NOT_ENOUGH_STANDARDS_PIPE
#define NOT_ENOUGH_STANDARDS_PIPE

#if defined(_WIN32)
    #define NES_WIN32_PIPE
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <Windows.h>
#elif defined(__unix__) || defined(__unix) || (defined(__APPLE__) && defined(__MACH__))
    #define NES_POSIX_PIPE
    #include <unistd.h>
    #include <fcntl.h>
    #include <sys/types.h>
    #include <sys/stat.h>
#else
    #error "Not enough standards does not support this environment."
#endif

#ifdef NES_INLINE_NAMESPACE
    #define NES_INLINE_NAMESPACE_BEGIN        \
        inline namespace NES_INLINE_NAMESPACE \
        {
    #define NES_INLINE_NAMESPACE_END }
#else
    #define NES_INLINE_NAMESPACE_BEGIN
    #define NES_INLINE_NAMESPACE_END
#endif

#include <vector>
#include <algorithm>
#include <streambuf>
#include <istream>
#include <ostream>
#include <memory>
#include <cassert>
#include <utility>

#if defined(NES_WIN32_PIPE)

namespace nes
{

NES_INLINE_NAMESPACE_BEGIN

inline constexpr const char pipe_root[] = "\\\\.\\pipe\\";

template<typename CharT, typename Traits>
class basic_pipe_istream;
template<typename CharT, typename Traits>
class basic_pipe_ostream;
template<typename CharT, typename Traits>
class basic_pipe_iostream;
template<typename CharT = char, typename Traits = std::char_traits<CharT>>
std::pair<basic_pipe_istream<CharT, Traits>, basic_pipe_ostream<CharT, Traits>> make_anonymous_pipe();

template<typename CharT, typename Traits = std::char_traits<CharT>>
class basic_pipe_streambuf : public std::basic_streambuf<CharT, Traits>
{
private:
    using parent_type = std::basic_streambuf<CharT, Traits>;

public:
    using char_type = CharT;
    using traits_type = Traits;
    using int_type = typename Traits::int_type;
    using pos_type = typename Traits::pos_type;
    using off_type = typename Traits::off_type;

private:
    std::size_t m_buf_size{1024};  // 默认1024，可配置

public:
    static constexpr std::size_t buf_size{1024};  // 保持向后兼容

public:
    basic_pipe_streambuf() = default;

    explicit basic_pipe_streambuf(const std::string& name, std::ios_base::openmode mode)
    {
        open(name, mode);
    }

    virtual ~basic_pipe_streambuf()
    {
        close();
    }

    basic_pipe_streambuf(const basic_pipe_streambuf&) = delete;
    basic_pipe_streambuf& operator=(const basic_pipe_streambuf&) = delete;

    basic_pipe_streambuf(basic_pipe_streambuf&& other) noexcept
    : parent_type{other}
    , m_buffer{std::move(other.m_buffer)}
    , m_handle{std::exchange(other.m_handle, INVALID_HANDLE_VALUE)}
    , m_mode{std::exchange(other.m_mode, std::ios_base::openmode{})}
    {
    }

    basic_pipe_streambuf& operator=(basic_pipe_streambuf&& other) noexcept
    {
        parent_type::operator=(other);
        m_buffer = std::move(other.m_buffer);
        m_handle = std::exchange(other.m_handle, m_handle);
        m_mode = std::exchange(other.m_mode, m_mode);

        return *this;
    }

    bool open(const std::string& name, std::ios_base::openmode mode, std::size_t buffer_size = 1024)
    {
        // 移除断言，支持双向管道
        // assert(!((mode & std::ios_base::in) && (mode & std::ios_base::out)) && "nes::basic_pipe_streambuf::open called with mode = std::ios_base::in | std::ios_base::out.");

        close();
        m_buf_size = buffer_size;  // 设置缓冲区大小

        const auto native_name{to_wide(pipe_root + name)};

        // 根据模式确定访问类型
        DWORD native_access_mode;
        DWORD native_pipe_mode;

        if ((mode & std::ios_base::in) && (mode & std::ios_base::out)) {
            // 双向模式
            native_access_mode = GENERIC_READ | GENERIC_WRITE;
            native_pipe_mode = PIPE_ACCESS_DUPLEX;
        } else if (mode & std::ios_base::in) {
            // 只读模式
            native_access_mode = GENERIC_READ;
            native_pipe_mode = PIPE_ACCESS_INBOUND;
        } else {
            // 只写模式
            native_access_mode = GENERIC_WRITE;
            native_pipe_mode = PIPE_ACCESS_OUTBOUND;
        }

        // 先尝试打开已存在的管道
        HANDLE handle = CreateFileW(std::data(native_name), native_access_mode, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if(handle == INVALID_HANDLE_VALUE)
        {
            if(GetLastError() == ERROR_FILE_NOT_FOUND)
            {
                // 管道不存在，创建新管道
                handle = CreateNamedPipeW(std::data(native_name), native_pipe_mode, PIPE_READMODE_BYTE | PIPE_WAIT, PIPE_UNLIMITED_INSTANCES, static_cast<DWORD>(m_buf_size), static_cast<DWORD>(m_buf_size), 0, nullptr);
                if(handle == INVALID_HANDLE_VALUE)
                {
                    return false;
                }

                // 等待客户端连接
                if(!ConnectNamedPipe(handle, nullptr))
                {
                    if(GetLastError() != ERROR_PIPE_CONNECTED)
                    {
                        CloseHandle(handle);
                        return false;
                    }
                }
            }
        }

        // 设置缓冲区和句柄
        m_buffer.resize(m_buf_size);
        parent_type::setp(std::data(m_buffer), std::data(m_buffer) + m_buf_size);
        m_handle = handle;
        m_mode = mode;

        return true;
    }

    /**
     * 以独占模式打开命名管道（强制重新创建）
     * 使用 FILE_FLAG_FIRST_PIPE_INSTANCE 确保只有一个服务器实例
     * 如果管道已存在，会尝试触发旧服务器关闭后重新创建
     */
    bool open_exclusive(const std::string& name, std::ios_base::openmode mode, std::size_t buffer_size = 1024)
    {
        close();
        m_buf_size = buffer_size;

        const auto native_name{to_wide(pipe_root + name)};

        // 确定管道模式
        DWORD native_pipe_mode;
        if ((mode & std::ios_base::in) && (mode & std::ios_base::out)) {
            native_pipe_mode = PIPE_ACCESS_DUPLEX;
        } else if (mode & std::ios_base::in) {
            native_pipe_mode = PIPE_ACCESS_INBOUND;
        } else {
            native_pipe_mode = PIPE_ACCESS_OUTBOUND;
        }

        // 尝试以 FILE_FLAG_FIRST_PIPE_INSTANCE 创建（确保唯一实例）
        HANDLE handle = CreateNamedPipeW(
            std::data(native_name),
            native_pipe_mode | FILE_FLAG_FIRST_PIPE_INSTANCE,  // 强制第一个实例
            PIPE_READMODE_BYTE | PIPE_WAIT,
            1,  // 只允许一个实例
            static_cast<DWORD>(m_buf_size),
            static_cast<DWORD>(m_buf_size),
            0,
            nullptr
        );

        if (handle == INVALID_HANDLE_VALUE)
        {
            DWORD error = GetLastError();

            if (error == ERROR_ACCESS_DENIED)
            {
                // 管道已存在，尝试连接并断开以触发服务器重启
                HANDLE client_handle = CreateFileW(
                    std::data(native_name),
                    GENERIC_READ | GENERIC_WRITE,
                    0,
                    nullptr,
                    OPEN_EXISTING,
                    0,
                    nullptr
                );

                if (client_handle != INVALID_HANDLE_VALUE)
                {
                    CloseHandle(client_handle);
                    Sleep(100);  // 等待旧服务器检测到断开
                }

                // 重试创建
                handle = CreateNamedPipeW(
                    std::data(native_name),
                    native_pipe_mode | FILE_FLAG_FIRST_PIPE_INSTANCE,
                    PIPE_READMODE_BYTE | PIPE_WAIT,
                    1,
                    static_cast<DWORD>(m_buf_size),
                    static_cast<DWORD>(m_buf_size),
                    0,
                    nullptr
                );

                if (handle == INVALID_HANDLE_VALUE)
                {
                    return false;
                }
            }
            else
            {
                return false;
            }
        }

        // 等待客户端连接
        if (!ConnectNamedPipe(handle, nullptr))
        {
            if (GetLastError() != ERROR_PIPE_CONNECTED)
            {
                CloseHandle(handle);
                return false;
            }
        }

        m_buffer.resize(m_buf_size);
        parent_type::setp(std::data(m_buffer), std::data(m_buffer) + m_buf_size);
        m_handle = handle;
        m_mode = mode;

        return true;
    }

    bool is_open() const noexcept
    {
        return m_handle != INVALID_HANDLE_VALUE;
    }

    void close()
    {
        if(is_open())
        {
            sync();

            m_mode = std::ios_base::openmode{};
            CloseHandle(std::exchange(m_handle, INVALID_HANDLE_VALUE));
            parent_type::setp(nullptr, nullptr);
            parent_type::setg(nullptr, nullptr, nullptr);
        }
    }

private:
    friend class process;
    friend std::pair<basic_pipe_istream<char_type, traits_type>, basic_pipe_ostream<char_type, traits_type>> make_anonymous_pipe<char_type, traits_type>();

    basic_pipe_streambuf(HANDLE handle, std::ios_base::openmode mode)
    : m_handle{handle}
    , m_mode{mode}
    {
        m_buffer.resize(buf_size);
        parent_type::setp(std::data(m_buffer), std::data(m_buffer) + buf_size);
    }

protected:
    virtual int sync() override
    {
        if(m_mode & std::ios_base::out)
        {
            const std::ptrdiff_t count{parent_type::pptr() - parent_type::pbase()};

            DWORD written{};
            if(!WriteFile(m_handle, reinterpret_cast<const CHAR*>(std::data(m_buffer)), static_cast<DWORD>(count) * sizeof(char_type), &written, nullptr))
            {
                return -1;
            }

            parent_type::setp(std::data(m_buffer), std::data(m_buffer) + buf_size);
        }

        return 0;
    }

    virtual int_type overflow(int_type c = traits_type::eof()) override
    {
        assert(m_mode & std::ios_base::out && "Write operation on a read only pipe.");

        if(traits_type::eq_int_type(c, traits_type::eof()))
        {
            DWORD written{};
            if(!WriteFile(m_handle, reinterpret_cast<const CHAR*>(std::data(m_buffer)), static_cast<DWORD>(buf_size) * sizeof(char_type), &written, nullptr))
            {
                return traits_type::eof();
            }

            parent_type::setp(std::data(m_buffer), std::data(m_buffer) + buf_size);
        }
        else
        {
            *parent_type::pptr() = traits_type::to_char_type(c);
            parent_type::pbump(1);
        }

        return traits_type::not_eof(c);
    }

    virtual std::streamsize xsputn(const char_type* s, std::streamsize count) override
    {
        assert(m_mode & std::ios_base::out && "Write operation on a read only pipe.");
        sync(); // empty putarea before performing a write

        DWORD written{};
        if(!WriteFile(m_handle, reinterpret_cast<const CHAR*>(s), static_cast<DWORD>(count) * sizeof(char_type), &written, nullptr))
        {
            return 0;
        }

        return static_cast<std::streamsize>(written);
    }

    virtual int_type underflow() override
    {
        assert(m_mode & std::ios_base::in && "Read operation on a write only pipe.");

        if(parent_type::gptr() == parent_type::egptr())
        {
            DWORD read{};
            if(!ReadFile(m_handle, reinterpret_cast<CHAR*>(std::data(m_buffer)), static_cast<DWORD>(buf_size * sizeof(char_type)), &read, nullptr) || read == 0)
            {
                return traits_type::eof();
            }

            parent_type::setg(std::data(m_buffer), std::data(m_buffer), std::data(m_buffer) + (read / sizeof(char_type)));
        }

        return traits_type::to_int_type(*parent_type::gptr());
    }

    virtual std::streamsize xsgetn(char_type* s, std::streamsize count) override
    {
        assert(m_mode & std::ios_base::in && "Read operation on a write only pipe.");

        // to support mixing formatted and unformatted input, we have to flush the get buffer
        const std::ptrdiff_t available = parent_type::egptr() - parent_type::gptr();
        if(available > 0)
        {
            const std::streamsize to_copy = (std::min)(static_cast<std::streamsize>(available), count);
            std::copy_n(parent_type::gptr(), to_copy, s);
            // if we still have buffered input update gptr
            if(available > count)
            {
                parent_type::setg(parent_type::eback(), parent_type::gptr() + count, parent_type::egptr());
                return count;
            }

            // resets get buffer, this will force an underflow on next formatted input
            parent_type::setg(nullptr, nullptr, nullptr);
            if(count == available)
            {
                return count;
            }

            // perform a read to fulfill the requested count if possible
            count -= available;
            s += available;
        }

        DWORD read{};
        if(!ReadFile(m_handle, reinterpret_cast<CHAR*>(s), static_cast<DWORD>(count) * sizeof(char_type), &read, nullptr))
        {
            return 0;
        }

        return static_cast<std::streamsize>(read / sizeof(char_type)) + available;
    }

private:
    std::wstring to_wide(std::string path)
    {
        assert(std::size(path) < 0x7FFFFFFFu && "Wrong path.");

        if(std::empty(path))
        {
            return {};
        }

        std::transform(std::begin(path), std::end(path), std::begin(path), [](char c)
        {
            return c == '/' ? '\\' : c;
        });

        std::wstring out_path{};
        out_path.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, std::data(path), static_cast<int>(std::size(path)), nullptr, 0)));

        if(!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, std::data(path), static_cast<int>(std::size(path)), std::data(out_path), static_cast<int>(std::size(out_path))))
        {
            throw std::runtime_error{"Failed to convert the path to wide."};
        }

        return out_path;
    }

private:
    std::vector<CharT> m_buffer{};
    HANDLE m_handle{INVALID_HANDLE_VALUE};
    std::ios_base::openmode m_mode{};
};

template<typename CharT, typename Traits = std::char_traits<CharT>>
class basic_pipe_istream : public std::basic_istream<CharT, Traits>
{
private:
    using parent_type = std::basic_istream<CharT, Traits>;

public:
    using char_type = CharT;
    using traits_type = Traits;
    using int_type = typename Traits::int_type;
    using pos_type = typename Traits::pos_type;
    using off_type = typename Traits::off_type;

public:
    basic_pipe_istream() = default;

    explicit basic_pipe_istream(const std::string& name,
                                std::ios_base::openmode mode = std::ios_base::in,
                                std::size_t buffer_size = 1024)
    : parent_type{nullptr}
    {
        parent_type::rdbuf(m_buffer.get());
        open(name, mode, buffer_size);
    }

    virtual ~basic_pipe_istream() = default;

    basic_pipe_istream(const basic_pipe_istream&) = delete;
    basic_pipe_istream& operator=(const basic_pipe_istream&) = delete;

    basic_pipe_istream(basic_pipe_istream&& other) noexcept
    : parent_type{std::move(other)}
    {
        std::swap(m_buffer, other.m_buffer);
        parent_type::rdbuf(m_buffer.get());
    }

    basic_pipe_istream& operator=(basic_pipe_istream&& other) noexcept
    {
        parent_type::operator=(std::move(other));
        std::swap(m_buffer, other.m_buffer);

        parent_type::rdbuf(m_buffer.get());

        return *this;
    }

    void open(const std::string& name,
              std::ios_base::openmode mode = std::ios_base::in,
              std::size_t buffer_size = 1024)
    {
        m_buffer->open(name, mode, buffer_size);
        parent_type::clear(m_buffer->is_open() ? std::ios_base::goodbit : std::ios_base::failbit);
    }

    bool is_open() const noexcept
    {
        return m_buffer->is_open();
    }

    void close()
    {
        m_buffer->close();
    }

    basic_pipe_streambuf<char_type, traits_type>* rdbuf() const noexcept
    {
        return m_buffer.get();
    }

private:
    friend class process;
    friend std::pair<basic_pipe_istream<char_type, traits_type>, basic_pipe_ostream<char_type, traits_type>> make_anonymous_pipe<char_type, traits_type>();

    basic_pipe_istream(basic_pipe_streambuf<char_type, traits_type> buffer)
    : parent_type{nullptr}
    , m_buffer{std::make_unique<basic_pipe_streambuf<char_type, traits_type>>(std::move(buffer))}
    {
        parent_type::rdbuf(m_buffer.get());
    }

private:
    std::unique_ptr<basic_pipe_streambuf<char_type, traits_type>> m_buffer{std::make_unique<basic_pipe_streambuf<char_type, traits_type>>()};
};

template<typename CharT, typename Traits = std::char_traits<CharT>>
class basic_pipe_ostream : public std::basic_ostream<CharT, Traits>
{
private:
    using parent_type = std::basic_ostream<CharT, Traits>;

public:
    using char_type = CharT;
    using traits_type = Traits;
    using int_type = typename Traits::int_type;
    using pos_type = typename Traits::pos_type;
    using off_type = typename Traits::off_type;

public:
    basic_pipe_ostream() = default;

    explicit basic_pipe_ostream(const std::string& name,
                                std::ios_base::openmode mode = std::ios_base::out,
                                std::size_t buffer_size = 1024)
    : parent_type{nullptr}
    {
        parent_type::rdbuf(m_buffer.get());
        open(name, mode, buffer_size);
    }

    virtual ~basic_pipe_ostream() = default;

    basic_pipe_ostream(const basic_pipe_ostream&) = delete;
    basic_pipe_ostream& operator=(const basic_pipe_ostream&) = delete;

    basic_pipe_ostream(basic_pipe_ostream&& other) noexcept
    : parent_type{std::move(other)}
    {
        std::swap(m_buffer, other.m_buffer);
        parent_type::rdbuf(m_buffer.get());
    }

    basic_pipe_ostream& operator=(basic_pipe_ostream&& other) noexcept
    {
        parent_type::operator=(std::move(other));
        std::swap(m_buffer, other.m_buffer);

        parent_type::rdbuf(m_buffer.get());

        return *this;
    }

    void open(const std::string& name,
              std::ios_base::openmode mode = std::ios_base::out,
              std::size_t buffer_size = 1024)
    {
        m_buffer->open(name, mode, buffer_size);
        parent_type::clear(m_buffer->is_open() ? std::ios_base::goodbit : std::ios_base::failbit);
    }

    bool is_open() const noexcept
    {
        return m_buffer->is_open();
    }

    void close()
    {
        m_buffer->close();
    }

    basic_pipe_streambuf<char_type, traits_type>* rdbuf() const noexcept
    {
        return m_buffer.get();
    }

private:
    friend class process;
    friend std::pair<basic_pipe_istream<char_type, traits_type>, basic_pipe_ostream<char_type, traits_type>> make_anonymous_pipe<char_type, traits_type>();

    basic_pipe_ostream(basic_pipe_streambuf<char_type, traits_type> buffer)
    : parent_type{nullptr}
    , m_buffer{std::make_unique<basic_pipe_streambuf<char_type, traits_type>>(std::move(buffer))}
    {
        parent_type::rdbuf(m_buffer.get());
    }

private:
    std::unique_ptr<basic_pipe_streambuf<char_type, traits_type>> m_buffer{std::make_unique<basic_pipe_streambuf<char_type, traits_type>>()};
};

template<typename CharT, typename Traits>
std::pair<basic_pipe_istream<CharT, Traits>, basic_pipe_ostream<CharT, Traits>> make_anonymous_pipe()
{
    HANDLE input{};
    HANDLE output{};

    if(!CreatePipe(&input, &output, nullptr, 0))
    {
        throw std::runtime_error{"Failed to create pipe"};
    }

    // clang-format off
    return std::make_pair(
        basic_pipe_istream<CharT, Traits>{basic_pipe_streambuf<CharT, Traits>{input, std::ios_base::in}},
        basic_pipe_ostream<CharT, Traits>{basic_pipe_streambuf<CharT, Traits>{output, std::ios_base::out}});
    // clang-format on
}

template<typename CharT, typename Traits = std::char_traits<CharT>>
class basic_pipe_iostream : public std::basic_iostream<CharT, Traits>
{
private:
  using parent_type = std::basic_iostream<CharT, Traits>;

public:
  using char_type = CharT;
  using traits_type = Traits;
  using int_type = typename Traits::int_type;
  using pos_type = typename Traits::pos_type;
  using off_type = typename Traits::off_type;

public:
  basic_pipe_iostream()
  : parent_type{nullptr}
  {
    parent_type::rdbuf(m_buffer.get());
  }

  explicit basic_pipe_iostream(const std::string& name,
                               std::ios_base::openmode mode = std::ios_base::in | std::ios_base::out,
                               std::size_t buffer_size = 1024)
  : parent_type{nullptr}
  {
    parent_type::rdbuf(m_buffer.get());
    open(name, mode, buffer_size);
  }

  virtual ~basic_pipe_iostream() = default;

  basic_pipe_iostream(const basic_pipe_iostream&) = delete;
  basic_pipe_iostream& operator=(const basic_pipe_iostream&) = delete;

  basic_pipe_iostream(basic_pipe_iostream&& other) noexcept
  : parent_type{std::move(other)}
  {
    std::swap(m_buffer, other.m_buffer);
    parent_type::rdbuf(m_buffer.get());
  }

  basic_pipe_iostream& operator=(basic_pipe_iostream&& other) noexcept
  {
    parent_type::operator=(std::move(other));
    std::swap(m_buffer, other.m_buffer);
    parent_type::rdbuf(m_buffer.get());
    return *this;
  }

  void open(const std::string& name,
            std::ios_base::openmode mode = std::ios_base::in | std::ios_base::out,
            std::size_t buffer_size = 1024)
  {
    m_buffer->open(name, mode, buffer_size);
    parent_type::clear(m_buffer->is_open() ? std::ios_base::goodbit : std::ios_base::failbit);
  }

  void open_exclusive(const std::string& name,
                      std::ios_base::openmode mode = std::ios_base::in | std::ios_base::out,
                      std::size_t buffer_size = 1024)
  {
    m_buffer->open_exclusive(name, mode, buffer_size);
    parent_type::clear(m_buffer->is_open() ? std::ios_base::goodbit : std::ios_base::failbit);
  }

  bool is_open() const noexcept
  {
    return m_buffer->is_open();
  }

  void close()
  {
    m_buffer->close();
  }

  basic_pipe_streambuf<char_type, traits_type>* rdbuf() const noexcept
  {
    return m_buffer.get();
  }

private:
  std::unique_ptr<basic_pipe_streambuf<char_type, traits_type>> m_buffer{
    std::make_unique<basic_pipe_streambuf<char_type, traits_type>>()
  };
};

using pipe_streambuf = basic_pipe_streambuf<char>;
using pipe_istream = basic_pipe_istream<char>;
using pipe_ostream = basic_pipe_ostream<char>;
using pipe_iostream = basic_pipe_iostream<char>;

NES_INLINE_NAMESPACE_END

}

#elif defined(NES_POSIX_PIPE)

namespace nes
{

NES_INLINE_NAMESPACE_BEGIN

inline constexpr const char pipe_root[] = "/tmp/";

template<typename CharT, typename Traits>
class basic_pipe_istream;
template<typename CharT, typename Traits>
class basic_pipe_ostream;
template<typename CharT = char, typename Traits = std::char_traits<CharT>>
std::pair<basic_pipe_istream<CharT, Traits>, basic_pipe_ostream<CharT, Traits>> make_anonymous_pipe();

template<typename CharT, typename Traits = std::char_traits<CharT>>
class basic_pipe_streambuf : public std::basic_streambuf<CharT, Traits>
{
private:
    using parent_type = std::basic_streambuf<CharT, Traits>;

public:
    using char_type = CharT;
    using traits_type = Traits;
    using int_type = typename Traits::int_type;
    using pos_type = typename Traits::pos_type;
    using off_type = typename Traits::off_type;

private:
    std::size_t m_buf_size{1024};  // 默认1024，可配置

public:
    static constexpr std::size_t buf_size{1024};  // 保持向后兼容

public:
    basic_pipe_streambuf() = default;

    explicit basic_pipe_streambuf(const std::string& name, std::ios_base::openmode mode)
    : parent_type{nullptr}
    {
        open(name, mode);
    }

    virtual ~basic_pipe_streambuf()
    {
        close();
    }

    basic_pipe_streambuf(const basic_pipe_streambuf&) = delete;
    basic_pipe_streambuf& operator=(const basic_pipe_streambuf&) = delete;

    basic_pipe_streambuf(basic_pipe_streambuf&& other) noexcept
    : parent_type{std::move(other)}
    , m_buffer{std::move(other.m_buffer)}
    , m_handle{std::exchange(other.m_handle, 0)}
    , m_mode{std::exchange(other.m_mode, std::ios_base::openmode{})}
    {
    }

    basic_pipe_streambuf& operator=(basic_pipe_streambuf&& other) noexcept
    {
        parent_type::operator=(std::move(other));
        m_buffer = std::move(other.m_buffer);
        m_handle = std::exchange(other.m_handle, m_handle);
        m_mode = std::exchange(other.m_mode, m_mode);

        return *this;
    }

    bool open(const std::string& name, std::ios_base::openmode mode)
    {
        assert(!((mode & std::ios_base::in) && (mode & std::ios_base::out)) && "nes::basic_pipe_streambuf::open called with mode = std::ios_base::in | std::ios_base::out.");

        close();

        const auto native_name{pipe_root + name};
        if(mkfifo(std::data(native_name), 0660) != 0 && errno != EEXIST)
        {
            return false;
        }

        const int native_mode{mode & std::ios_base::in ? O_RDONLY : O_WRONLY};
        int handle = ::open(std::data(native_name), native_mode);
        if(handle < 0)
        {
            return false;
        }

        m_buffer.resize(buf_size);
        parent_type::setp(std::data(m_buffer), std::data(m_buffer) + buf_size);
        m_handle = handle;
        m_mode = mode;

        return true;
    }

    bool is_open() const noexcept
    {
        return m_handle;
    }

    void close()
    {
        if(is_open())
        {
            sync();

            m_mode = std::ios_base::openmode{};
            ::close(std::exchange(m_handle, 0));
            parent_type::setp(nullptr, nullptr);
            parent_type::setg(nullptr, nullptr, nullptr);
        }
    }

private:
    friend class process;
    friend std::pair<basic_pipe_istream<char_type, traits_type>, basic_pipe_ostream<char_type, traits_type>> make_anonymous_pipe<char_type, traits_type>();

    basic_pipe_streambuf(int handle, std::ios_base::openmode mode)
    : m_handle{handle}
    , m_mode{mode}
    {
        m_buffer.resize(buf_size);
        parent_type::setp(std::data(m_buffer), std::data(m_buffer) + buf_size);
    }

protected:
    virtual int sync() override
    {
        if(m_mode & std::ios_base::out)
        {
            const std::ptrdiff_t count{parent_type::pptr() - parent_type::pbase()};

            if(write(m_handle, reinterpret_cast<const char*>(std::data(m_buffer)), count * sizeof(char_type)) < 0)
            {
                return -1;
            }

            parent_type::setp(std::data(m_buffer), std::data(m_buffer) + buf_size);
        }

        return 0;
    }

    virtual int_type overflow(int_type c = traits_type::eof()) override
    {
        assert(m_mode & std::ios_base::out && "Write operation on a read only pipe.");

        if(traits_type::eq_int_type(c, traits_type::eof()))
        {
            if(write(m_handle, reinterpret_cast<const char*>(std::data(m_buffer)), std::size(m_buffer) * sizeof(char_type)))
            {
                return traits_type::eof();
            }

            parent_type::setp(std::data(m_buffer), std::data(m_buffer) + buf_size);
        }
        else
        {
            *parent_type::pptr() = traits_type::to_char_type(c);
            parent_type::pbump(1);
        }

        return traits_type::not_eof(c);
    }

    virtual std::streamsize xsputn(const char_type* s, std::streamsize count) override
    {
        assert(m_mode & std::ios_base::out && "Write operation on a read only pipe.");
        sync(); // empty putarea before performing a write

        const auto written = write(m_handle, reinterpret_cast<const char*>(s), count * sizeof(char_type));
        if(written < 0)
        {
            return 0;
        }

        return static_cast<std::streamsize>(written);
    }

    virtual int_type underflow() override
    {
        assert(m_mode & std::ios_base::in && "Read operation on a write only pipe.");

        if(parent_type::gptr() == parent_type::egptr())
        {
            const auto _read = read(m_handle, reinterpret_cast<char*>(std::data(m_buffer)), buf_size * sizeof(char_type));
            if(_read <= 0)
            {
                return traits_type::eof();
            }

            parent_type::setg(std::data(m_buffer), std::data(m_buffer), std::data(m_buffer) + (_read / sizeof(char_type)));
        }

        return traits_type::to_int_type(*parent_type::gptr());
    }

    virtual std::streamsize xsgetn(char_type* s, std::streamsize count) override
    {
        assert(m_mode & std::ios_base::in && "Read operation on a write only pipe.");

        // to support mixing formatted and unformatted input, we have to flush the get buffer
        const std::ptrdiff_t available = parent_type::egptr() - parent_type::gptr();
        if(available > 0)
        {
            const std::streamsize to_copy = (std::min)(static_cast<std::streamsize>(available), count);
            std::copy_n(parent_type::gptr(), to_copy, s);
            // if we still have buffered input update gptr
            if(available > count)
            {
                parent_type::setg(parent_type::eback(), parent_type::gptr() + count, parent_type::egptr());
                return count;
            }

            // resets get buffer, this will force an underflow on next formatted input
            parent_type::setg(nullptr, nullptr, nullptr);
            if(count == available)
            {
                return count;
            }

            // perform a read to fulfill the requested count if possible
            count -= available;
            s += available;
        }

        const auto _read = read(m_handle, reinterpret_cast<char*>(s), count * sizeof(char_type));
        if(_read < 0)
        {
            return 0;
        }

        return static_cast<std::streamsize>(_read / sizeof(char_type)) + available;
    }

private:
    std::vector<CharT> m_buffer{};
    int m_handle{};
    std::ios_base::openmode m_mode{};
};

template<typename CharT, typename Traits = std::char_traits<CharT>>
class basic_pipe_istream : public std::basic_istream<CharT, Traits>
{
private:
    using parent_type = std::basic_istream<CharT, Traits>;

public:
    using char_type = CharT;
    using traits_type = Traits;
    using int_type = typename Traits::int_type;
    using pos_type = typename Traits::pos_type;
    using off_type = typename Traits::off_type;

public:
    basic_pipe_istream() = default;

    explicit basic_pipe_istream(const std::string& name,
                                std::ios_base::openmode mode = std::ios_base::in,
                                std::size_t buffer_size = 1024)
    : parent_type{nullptr}
    {
        parent_type::rdbuf(m_buffer.get());
        open(name, mode, buffer_size);
    }

    virtual ~basic_pipe_istream() = default;

    basic_pipe_istream(const basic_pipe_istream&) = delete;
    basic_pipe_istream& operator=(const basic_pipe_istream&) = delete;

    basic_pipe_istream(basic_pipe_istream&& other) noexcept
    : parent_type{std::move(other)}
    {
        std::swap(m_buffer, other.m_buffer);
        parent_type::rdbuf(m_buffer.get());
    }

    basic_pipe_istream& operator=(basic_pipe_istream&& other) noexcept
    {
        parent_type::operator=(std::move(other));
        std::swap(m_buffer, other.m_buffer);

        parent_type::rdbuf(m_buffer.get());

        return *this;
    }

    void open(const std::string& name,
              std::ios_base::openmode mode = std::ios_base::in,
              std::size_t buffer_size = 1024)
    {
        m_buffer->open(name, mode, buffer_size);
        parent_type::clear(m_buffer->is_open() ? std::ios_base::goodbit : std::ios_base::failbit);
    }

    bool is_open() const noexcept
    {
        return m_buffer->is_open();
    }

    void close()
    {
        m_buffer->close();
    }

    basic_pipe_streambuf<char_type, traits_type>* rdbuf() const noexcept
    {
        return m_buffer.get();
    }

private:
    friend class process;
    friend std::pair<basic_pipe_istream<char_type, traits_type>, basic_pipe_ostream<char_type, traits_type>> make_anonymous_pipe<char_type, traits_type>();

    basic_pipe_istream(basic_pipe_streambuf<char_type, traits_type> buffer)
    : parent_type{nullptr}
    , m_buffer{std::make_unique<basic_pipe_streambuf<char_type, traits_type>>(std::move(buffer))}
    {
        parent_type::rdbuf(m_buffer.get());
    }

private:
    std::unique_ptr<basic_pipe_streambuf<char_type, traits_type>> m_buffer{std::make_unique<basic_pipe_streambuf<char_type, traits_type>>()};
};

template<typename CharT, typename Traits = std::char_traits<CharT>>
class basic_pipe_ostream : public std::basic_ostream<CharT, Traits>
{
private:
    using parent_type = std::basic_ostream<CharT, Traits>;

public:
    using char_type = CharT;
    using traits_type = Traits;
    using int_type = typename Traits::int_type;
    using pos_type = typename Traits::pos_type;
    using off_type = typename Traits::off_type;

public:
    basic_pipe_ostream() = default;

    explicit basic_pipe_ostream(const std::string& name,
                                std::ios_base::openmode mode = std::ios_base::out,
                                std::size_t buffer_size = 1024)
    : parent_type{nullptr}
    {
        parent_type::rdbuf(m_buffer.get());
        open(name, mode, buffer_size);
    }

    virtual ~basic_pipe_ostream() = default;

    basic_pipe_ostream(const basic_pipe_ostream&) = delete;
    basic_pipe_ostream& operator=(const basic_pipe_ostream&) = delete;

    basic_pipe_ostream(basic_pipe_ostream&& other) noexcept
    : parent_type{std::move(other)}
    {
        std::swap(m_buffer, other.m_buffer);
        parent_type::rdbuf(m_buffer.get());
    }

    basic_pipe_ostream& operator=(basic_pipe_ostream&& other) noexcept
    {
        parent_type::operator=(std::move(other));
        std::swap(m_buffer, other.m_buffer);

        parent_type::rdbuf(m_buffer.get());

        return *this;
    }

    void open(const std::string& name,
              std::ios_base::openmode mode = std::ios_base::out,
              std::size_t buffer_size = 1024)
    {
        m_buffer->open(name, mode, buffer_size);
        parent_type::clear(m_buffer->is_open() ? std::ios_base::goodbit : std::ios_base::failbit);
    }

    bool is_open() const noexcept
    {
        return m_buffer->is_open();
    }

    void close()
    {
        m_buffer->close();
    }

    basic_pipe_streambuf<char_type, traits_type>* rdbuf() const noexcept
    {
        return m_buffer.get();
    }

private:
    friend class process;
    friend std::pair<basic_pipe_istream<char_type, traits_type>, basic_pipe_ostream<char_type, traits_type>> make_anonymous_pipe<char_type, traits_type>();

    basic_pipe_ostream(basic_pipe_streambuf<char_type, traits_type> buffer)
    : parent_type{nullptr}
    , m_buffer{std::make_unique<basic_pipe_streambuf<char_type, traits_type>>(std::move(buffer))}
    {
        parent_type::rdbuf(m_buffer.get());
    }

private:
    std::unique_ptr<basic_pipe_streambuf<char_type, traits_type>> m_buffer{std::make_unique<basic_pipe_streambuf<char_type, traits_type>>()};
};

template<typename CharT, typename Traits>
std::pair<basic_pipe_istream<CharT, Traits>, basic_pipe_ostream<CharT, Traits>> make_anonymous_pipe()
{
    int fd[2];

    if(pipe(fd))
    {
        throw std::runtime_error{"Failed to create pipe"};
    }

    // clang-format off
    return std::make_pair(
        basic_pipe_istream<CharT, Traits>{basic_pipe_streambuf<CharT, Traits>{fd[0], std::ios_base::in}},
        basic_pipe_ostream<CharT, Traits>{basic_pipe_streambuf<CharT, Traits>{fd[1], std::ios_base::out}});
    // clang-format on
}

using pipe_streambuf = basic_pipe_streambuf<char>;
using pipe_istream = basic_pipe_istream<char>;
using pipe_ostream = basic_pipe_ostream<char>;

NES_INLINE_NAMESPACE_END

}

#endif

#endif
