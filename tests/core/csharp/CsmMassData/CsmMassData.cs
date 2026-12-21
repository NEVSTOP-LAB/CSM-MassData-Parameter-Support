// <copyright file="CsmMassData.cs">
// MIT 许可证 —— 详见仓库根目录的 LICENSE 文件。
// </copyright>

using System.Globalization;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;

namespace Csm.MassData;

/// <summary>与共享核心一致的返回状态。</summary>
public enum CsmMassDataStatus
{
    Ok = 0,
    InvalidArgument = -1,
    BufferTooSmall = -2,
    ParseError = -3,
    Overwritten = -4,
    CacheTooSmall = -5,
    NoMemory = -6,
    IoError = -7,
    AbiMismatch = -8,
    ArenaNameError = -9,
}

/// <summary>描述一次 MassData 读或写的起点和长度。</summary>
public readonly struct CsmMassDataOperation : IEquatable<CsmMassDataOperation>
{
    public CsmMassDataOperation(ulong start, ulong size, ulong total = 0)
    {
        this.Start = start;
        this.Size = size;
        this.Total = total;
    }

    public ulong Start { get; }

    public ulong Size { get; }

    public ulong Total { get; }

    public bool Equals(CsmMassDataOperation other)
        => this.Start == other.Start && this.Size == other.Size && this.Total == other.Total;

    public override bool Equals(object? obj)
        => obj is CsmMassDataOperation other && this.Equals(other);

    public override int GetHashCode() => HashCode.Combine(this.Start, this.Size, this.Total);

    public static bool operator ==(CsmMassDataOperation left, CsmMassDataOperation right)
        => left.Equals(right);

    public static bool operator !=(CsmMassDataOperation left, CsmMassDataOperation right)
        => !left.Equals(right);
}

/// <summary>CsmMassData 返回错误时抛出的异常。</summary>
public sealed class CsmMassDataException : Exception
{
    public CsmMassDataException(CsmMassDataStatus status, string message)
        : base(message)
    {
        this.Status = status;
    }

    public CsmMassDataException(CsmMassDataStatus status, string message, Exception innerException)
        : base(message, innerException)
    {
        this.Status = status;
    }

    public CsmMassDataStatus Status { get; }
}

/// <summary>MassData 共享数据的 C# 绑定。</summary>
public static class CsmMassData
{
    public const int DefaultCacheSize = 50_000_000;
    public const int MaxArgumentLength = 256;
    public const int MaxDataTypeLength = 128;

    private const string LibraryName = "csm_massdata";
    private const int AbiVersion = 2;
    private const ulong MaxCacheSize = 1024UL * 1024UL * 1024UL;
    private const ulong DirectReadLimit = 1024UL * 1024UL;
    private static readonly object AbiVersionLock = new();
    private static int abiVersionValidated;

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeOperation
    {
        public int Start;
        public int Size;
        public int Total;
    }

    static CsmMassData()
    {
        NativeLibrary.SetDllImportResolver(typeof(CsmMassData).Assembly, ResolveLibrary);
    }

    private static IntPtr ResolveLibrary(
        string libraryName,
        Assembly assembly,
        DllImportSearchPath? searchPath)
    {
        if (!string.Equals(libraryName, LibraryName, StringComparison.Ordinal))
        {
            return IntPtr.Zero;
        }

        string? configured = Environment.GetEnvironmentVariable("CSM_MASSDATA_LIBRARY");
        if (!string.IsNullOrEmpty(configured))
        {
            if (NativeLibrary.TryLoad(configured, out IntPtr configuredHandle))
            {
                return configuredHandle;
            }

            throw new DllNotFoundException(
                $"CSM_MASSDATA_LIBRARY 指向的核心库无法加载：{configured}");
        }

        string tag = Environment.Is64BitProcess
            ? (RuntimeInformation.ProcessArchitecture.ToString() == "Arm64" ? "arm64" : "x64")
            : "x86";
        string[] names = OperatingSystem.IsWindows()
            ? new[] { $"csm_massdata.{tag}.dll" }
            : new[] { $"libcsm_massdata.{tag}.so", $"libcsm_massdata.{tag}.so.1" };
        string? assemblyDirectory = Path.GetDirectoryName(assembly.Location);
        foreach (string? directory in new[] { AppContext.BaseDirectory, assemblyDirectory })
        {
            if (string.IsNullOrEmpty(directory))
            {
                continue;
            }

            foreach (string name in names)
            {
                string candidate = Path.Combine(directory, name);
                if (File.Exists(candidate) && NativeLibrary.TryLoad(candidate, out IntPtr handle))
                {
                    return handle;
                }
            }
        }

        return IntPtr.Zero;
    }

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern uint CSM_MassDataGetAbiVersion();

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern int CSM_ConfigMassDataParameterCacheSize(int size, int reset);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern unsafe int CSM_ConvertMassDataToArgument(
        byte* data,
        nuint dataSize,
        byte* argument,
        nuint argumentCap);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern unsafe int CSM_ConvertMassDataToArgumentWithDataType(
        byte* data,
        nuint dataSize,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string? dataType,
        byte* argument,
        nuint argumentCap);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern unsafe int CSM_ConvertArgumentToMassData(
        byte* argument,
        byte* data,
        nuint dataCap,
        out nuint dataSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern unsafe int CSM_SimulateMassData(
        byte* argument,
        byte* dataType,
        byte* data,
        nuint dataCap,
        out nuint dataSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern unsafe int CSM_MassDataResolveArgument(
        byte* argument,
        out nuint dataSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern unsafe int CSM_MassDataDataTypeString(
        byte* argument,
        byte* argumentDup,
        nuint argumentDupCap,
        byte* dataType,
        nuint dataTypeCap);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern int CSM_MassDataParameterStatus(
        out NativeOperation activeRead,
        out NativeOperation activeWrite,
        out int cacheSize);

    /// <summary>配置共享区域容量，丢弃所有参与者当前使用的数据。</summary>
    public static void ConfigMassDataParameterCacheSize(int size, bool reset = false)
    {
        EnsureAbiVersion();
        if (size <= 0)
        {
            throw new CsmMassDataException(
                CsmMassDataStatus.InvalidArgument,
                $"缓冲区大小必须为正数，但收到 {size}。");
        }

        ThrowIfError(CSM_ConfigMassDataParameterCacheSize(size, reset ? 1 : 0));
    }

    public static unsafe string ConvertMassDataToArgument(ReadOnlySpan<byte> data)
        => Encode(data, dataType: null);

    public static string ConvertMassDataToArgument(byte[]? data)
        => Encode(data is null ? ReadOnlySpan<byte>.Empty : data.AsSpan(), dataType: null);

    public static unsafe string ConvertMassDataToArgumentWithDataType(
        ReadOnlySpan<byte> data,
        string dataType)
    {
        if (dataType is null)
        {
            throw new CsmMassDataException(
                CsmMassDataStatus.InvalidArgument,
                "dataType 不能为 null。");
        }

        return Encode(data, dataType);
    }

    public static string ConvertMassDataToArgumentWithDataType(byte[]? data, string dataType)
        => ConvertMassDataToArgumentWithDataType(
            data is null ? ReadOnlySpan<byte>.Empty : data.AsSpan(),
            dataType);

    public static unsafe byte[] ConvertArgumentToMassData(string argument)
    {
        if (argument is null)
        {
            throw new CsmMassDataException(
                CsmMassDataStatus.InvalidArgument,
                "argument 不能为 null。");
        }

        if (argument.IndexOf('\0') >= 0)
        {
            throw new CsmMassDataException(CsmMassDataStatus.ParseError, "参数包含 NUL 字符。");
        }

        EnsureAbiVersion();
        if (argument.Length == 0)
        {
            return Array.Empty<byte>();
        }

        byte[] text = Encoding.UTF8.GetBytes(argument + "\0");
        ulong parsedSize = ParseArgumentSize(argument);
        if (parsedSize > MaxCacheSize)
        {
            throw new CsmMassDataException(
                CsmMassDataStatus.CacheTooSmall,
                $"参数 Size 字段为 {parsedSize}，超出核心支持的最大容量。");
        }

        if (parsedSize > (ulong)Array.MaxLength)
        {
            throw new CsmMassDataException(
                CsmMassDataStatus.ParseError,
                $"参数 Size 字段为 {parsedSize}，超出当前运行时支持的最大数组长度。");
        }

        if (parsedSize > DirectReadLimit)
        {
            fixed (byte* textPtr = text)
            {
                ThrowIfError(CSM_MassDataResolveArgument(textPtr, out _));
            }
        }

        byte[] result = new byte[(int)parsedSize];
        for (int attempt = 0; attempt < 2; attempt++)
        {
            nuint copied;
            int status;
            fixed (byte* textPtr = text)
            fixed (byte* resultPtr = result)
            {
                status = CSM_ConvertArgumentToMassData(
                    textPtr,
                    resultPtr,
                    (nuint)result.Length,
                    out copied);
            }

            if (status == (int)CsmMassDataStatus.BufferTooSmall &&
                copied > (nuint)result.Length && copied <= (nuint)Array.MaxLength)
            {
                result = new byte[(int)copied];
                continue;
            }

            ThrowIfError(status);
            if (copied != (nuint)result.Length)
            {
                throw new CsmMassDataException(
                    CsmMassDataStatus.IoError,
                    $"核心返回了 {copied} 字节，与请求的大小 {result.Length} 不一致。");
            }

            return result;
        }

        throw new CsmMassDataException(
            CsmMassDataStatus.BufferTooSmall,
            "共享数据大小在读取期间持续变化。");
    }

    public static unsafe byte[] SimulateMassData(string argument, string dataType)
    {
        if (argument is null || dataType is null)
        {
            throw new CsmMassDataException(CsmMassDataStatus.InvalidArgument, "参数不能为 null。");
        }
        if (argument.IndexOf('\0') >= 0 || dataType.IndexOf('\0') >= 0)
        {
            throw new CsmMassDataException(CsmMassDataStatus.ParseError, "参数包含 NUL 字符。");
        }
        EnsureAbiVersion();
        byte[] text = Encoding.UTF8.GetBytes(argument + "\0");
        byte[] type = Encoding.UTF8.GetBytes(dataType + "\0");
        fixed (byte* textPtr = text)
        fixed (byte* typePtr = type)
        {
            int status = CSM_SimulateMassData(textPtr, typePtr, null, 0, out nuint size);
            if (status != (int)CsmMassDataStatus.BufferTooSmall)
            {
                ThrowIfError(status);
            }
            if (size > (nuint)Array.MaxLength)
            {
                throw new CsmMassDataException(CsmMassDataStatus.ParseError, "模拟数据过大。");
            }
            byte[] result = new byte[(int)size];
            fixed (byte* resultPtr = result)
            {
                ThrowIfError(CSM_SimulateMassData(textPtr, typePtr, resultPtr, size, out nuint copied));
                if (copied != size)
                {
                    throw new CsmMassDataException(CsmMassDataStatus.IoError, "模拟数据长度不匹配。");
                }
            }
            return result;
        }
    }

    public static string MassDataDataTypeString(string argument)
    {
        if (argument is null)
        {
            throw new CsmMassDataException(
                CsmMassDataStatus.InvalidArgument,
                "argument 不能为 null。");
        }

        if (argument.IndexOf('\0') >= 0)
        {
            throw new CsmMassDataException(CsmMassDataStatus.ParseError, "参数包含 NUL 字符。");
        }

        EnsureAbiVersion();
        byte[] text = Encoding.UTF8.GetBytes(argument + "\0");
        byte[] dataType = new byte[text.Length];
        int status;
        unsafe
        {
            fixed (byte* textPtr = text)
            fixed (byte* typePtr = dataType)
            {
                status = CSM_MassDataDataTypeString(
                    textPtr,
                    argumentDup: null,
                    argumentDupCap: 0,
                    typePtr,
                    (nuint)dataType.Length);
            }
        }

        ThrowIfError(status);
        int length = Array.IndexOf(dataType, (byte)0);
        if (length < 0)
        {
            length = dataType.Length;
        }

        return Encoding.UTF8.GetString(dataType, 0, length);
    }

    public static string MassDataDataTypeString(string argument, out string argumentDup)
    {
        string result = MassDataDataTypeString(argument);
        argumentDup = argument;
        return result;
    }

    public static void MassDataParameterStatus(
        out CsmMassDataOperation activeRead,
        out CsmMassDataOperation activeWrite,
        out int cacheSize)
    {
        EnsureAbiVersion();
        ThrowIfError(CSM_MassDataParameterStatus(
            out NativeOperation read,
            out NativeOperation write,
            out int cache));
        activeRead = new CsmMassDataOperation((ulong)read.Start, (ulong)read.Size, (ulong)read.Total);
        activeWrite = new CsmMassDataOperation((ulong)write.Start, (ulong)write.Size, (ulong)write.Total);
        cacheSize = cache;
    }

    private static unsafe string Encode(ReadOnlySpan<byte> data, string? dataType)
    {
        EnsureAbiVersion();
        byte[] argument = new byte[MaxArgumentLength];
        int status;
        fixed (byte* dataPtr = data)
        fixed (byte* argumentPtr = argument)
        {
            status = dataType is null
                ? CSM_ConvertMassDataToArgument(
                    dataPtr,
                    (nuint)data.Length,
                    argumentPtr,
                    (nuint)argument.Length)
                : CSM_ConvertMassDataToArgumentWithDataType(
                    dataPtr,
                    (nuint)data.Length,
                    dataType,
                    argumentPtr,
                    (nuint)argument.Length);
        }

        ThrowIfError(status);
        int length = Array.IndexOf(argument, (byte)0);
        if (length < 0)
        {
            length = argument.Length;
        }

        return Encoding.UTF8.GetString(argument, 0, length);
    }

    private static void ThrowIfError(int status)
    {
        if (status == 0)
        {
            return;
        }

        CsmMassDataStatus code = (CsmMassDataStatus)status;
        throw new CsmMassDataException(code, $"MassData 操作失败：{code} ({status})。");
    }

    private static void EnsureAbiVersion()
    {
        if (Volatile.Read(ref abiVersionValidated) != 0)
        {
            return;
        }

        lock (AbiVersionLock)
        {
            if (abiVersionValidated != 0)
            {
                return;
            }

            uint version = CSM_MassDataGetAbiVersion();
            if (version != AbiVersion)
            {
                throw new CsmMassDataException(
                    CsmMassDataStatus.AbiMismatch,
                    "csm_massdata ABI 版本与 C# 绑定不一致。");
            }

            Volatile.Write(ref abiVersionValidated, 1);
        }
    }

    private static ulong ParseArgumentSize(string argument)
    {
        const string prefix = "<MassData>Start:";
        const string sizeLabel = ";Size:";
        if (!argument.StartsWith(prefix, StringComparison.Ordinal))
        {
            throw new CsmMassDataException(CsmMassDataStatus.ParseError, "参数格式无效。");
        }

        int separator = argument.IndexOf(sizeLabel, prefix.Length, StringComparison.Ordinal);
        int valueStart = separator + sizeLabel.Length;
        int valueEnd = valueStart;
        while (valueEnd < argument.Length && argument[valueEnd] >= '0' && argument[valueEnd] <= '9')
        {
            valueEnd++;
        }

        if (separator < 0 || !ulong.TryParse(
            argument.AsSpan(valueStart, valueEnd - valueStart),
                NumberStyles.None,
                CultureInfo.InvariantCulture,
                out ulong size))
        {
            throw new CsmMassDataException(CsmMassDataStatus.ParseError, "参数 Size 字段无效。");
        }

        return size;
    }
}
