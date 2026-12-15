// <copyright file="CsmMassData.cs">
// MIT 许可证 —— 详见仓库根目录的 LICENSE 文件。
// </copyright>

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
    public CsmMassDataOperation(ulong start, ulong size)
    {
        this.Start = start;
        this.Size = size;
    }

    public ulong Start { get; }

    public ulong Size { get; }

    public bool Equals(CsmMassDataOperation other)
        => this.Start == other.Start && this.Size == other.Size;

    public override bool Equals(object? obj)
        => obj is CsmMassDataOperation other && this.Equals(other);

    public override int GetHashCode() => HashCode.Combine(this.Start, this.Size);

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
    public const int DefaultCacheSize = 50 * 1024 * 1024;
    public const int MaxArgumentLength = 256;
    public const int MaxDataTypeLength = 128;

    private const string LibraryName = "csm_massdata";
    private const int AbiVersion = 1;

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeOperation
    {
        public ulong Start;
        public ulong Size;
    }

    static CsmMassData()
    {
        NativeLibrary.SetDllImportResolver(typeof(CsmMassData).Assembly, ResolveLibrary);
        if (CSM_MassDataGetAbiVersion() != AbiVersion)
        {
            throw new InvalidOperationException("csm_massdata ABI 版本与 C# 绑定不一致。");
        }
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
        if (!string.IsNullOrEmpty(configured) &&
            NativeLibrary.TryLoad(configured, out IntPtr configuredHandle))
        {
            return configuredHandle;
        }

        string[] names = OperatingSystem.IsWindows()
            ? new[] { "csm_massdata.dll" }
            : new[] { "libcsm_massdata.so", "libcsm_massdata.so.1" };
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
    private static extern int CSM_ConfigMassDataParameterCacheSize(nuint size);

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
        out nuint cacheSize);

    /// <summary>配置共享区域容量，丢弃所有参与者当前使用的数据。</summary>
    public static void ConfigMassDataParameterCacheSize(int size)
    {
        if (size <= 0)
        {
            throw new CsmMassDataException(
                CsmMassDataStatus.InvalidArgument,
                $"缓冲区大小必须为正数，但收到 {size}。");
        }

        ThrowIfError(CSM_ConfigMassDataParameterCacheSize((nuint)size));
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

        byte[] text = Encoding.UTF8.GetBytes(argument + "\0");
        nuint size;
        fixed (byte* textPtr = text)
        {
            ThrowIfError(CSM_MassDataResolveArgument(textPtr, out size));
        }

        if (size > (nuint)Array.MaxLength)
        {
            throw new CsmMassDataException(
                CsmMassDataStatus.ParseError,
                $"参数 Size 字段为 {(ulong)size}，超出当前运行时支持的最大数组长度。");
        }

        byte[] result = new byte[(int)size];
        nuint copied;
        fixed (byte* textPtr = text)
        fixed (byte* resultPtr = result)
        {
            ThrowIfError(CSM_ConvertArgumentToMassData(
                textPtr,
                resultPtr,
                (nuint)result.Length,
                out copied));
        }

        if (copied != size)
        {
            throw new CsmMassDataException(
                CsmMassDataStatus.IoError,
                $"核心返回了 {copied} 字节，与已校验的大小 {(ulong)size} 不一致。");
        }

        return result;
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

        byte[] text = Encoding.UTF8.GetBytes(argument + "\0");
        byte[] dataType = new byte[MaxDataTypeLength];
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
        ThrowIfError(CSM_MassDataParameterStatus(
            out NativeOperation read,
            out NativeOperation write,
            out nuint cache));
        activeRead = new CsmMassDataOperation(read.Start, read.Size);
        activeWrite = new CsmMassDataOperation(write.Start, write.Size);
        cacheSize = cache > int.MaxValue ? int.MaxValue : (int)cache;
    }

    private static unsafe string Encode(ReadOnlySpan<byte> data, string? dataType)
    {
        if (dataType is not null && Encoding.UTF8.GetByteCount(dataType) + 1 > MaxDataTypeLength)
        {
            throw new CsmMassDataException(
                CsmMassDataStatus.BufferTooSmall,
                "dataType 超过最大长度。");
        }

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
}
