#nullable disable
using System;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;

namespace CsmFeature;

/// <summary>功能库返回非零状态时抛出的异常。</summary>
public sealed class CsmFeatureException : Exception
{
    public CsmFeatureException(int status, string message)
        : base(message)
    {
        this.Status = status;
    }

    public int Status { get; }
}

public sealed class LabViewSineFeature
{
    public string GenerateSineMassData(
        int sampleCount,
        double sampleRate,
        double frequency,
        double amplitude,
        double offset,
        double phase)
    {
        return SineFeature.GenerateSineMassData(
            sampleCount, sampleRate, frequency, amplitude, offset, phase);
    }

    public double[] VerifySineMassData(string argument, double sampleRate)
    {
        return SineFeature.VerifySineMassData(argument, sampleRate);
    }
}

/// <summary>供 LabVIEW 或其他程序调用的正弦波 MassData 测试功能。</summary>
public static class SineFeature
{
    public const string DataType = "1D DBL";
    public const int MinSamples = 4;
    public const int ResultCount = 5;

#if NET8_0_OR_GREATER
    private const string LibraryName = "csm_massdata";
#elif CSM_MASSDATA_X86
    private const string LibraryName = "csm_massdata.x86.dll";
#else
    private const string LibraryName = "csm_massdata.x64.dll";
#endif
    private const int AbiVersion = 2;
    private const int MaxArgumentLength = 256;
    private const int MaxDataTypeLength = 128;
    private const int InvalidArgument = -1;
    private const int ParseError = -3;
    private const int Overwritten = -4;
    private const int AbiMismatch = -8;
    private static readonly object AbiLock = new object();
    private static bool abiChecked;

#if NET8_0_OR_GREATER
    static SineFeature()
    {
        NativeLibrary.SetDllImportResolver(typeof(SineFeature).Assembly, ResolveLibrary);
    }
#else
    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr LoadLibraryW(string lpLibFileName);

    static SineFeature()
    {
        PreloadNativeLibrary();
    }

    private static void PreloadNativeLibrary()
    {
        if (!RuntimeInformation.IsOSPlatform(OSPlatform.Windows))
        {
            return;
        }

        string configured = Environment.GetEnvironmentVariable("CSM_MASSDATA_LIBRARY");
        if (!string.IsNullOrEmpty(configured))
        {
            if (LoadLibraryW(configured) == IntPtr.Zero)
            {
                throw new DllNotFoundException($"CSM_MASSDATA_LIBRARY 指向的核心库无法加载：{configured}");
            }
            return;
        }

        string directory = Path.GetDirectoryName(typeof(SineFeature).Assembly.Location);
        if (!string.IsNullOrEmpty(directory))
        {
            string candidate = Path.Combine(directory, NativeLibraryNames()[0]);
            if (File.Exists(candidate) && LoadLibraryW(candidate) == IntPtr.Zero)
            {
                throw new DllNotFoundException($"核心库无法加载：{candidate}");
            }
        }
    }
#endif

#if NET8_0_OR_GREATER
    private static IntPtr ResolveLibrary(
        string libraryName,
        Assembly assembly,
        DllImportSearchPath? searchPath)
    {
        if (!string.Equals(libraryName, LibraryName, StringComparison.Ordinal))
        {
            return IntPtr.Zero;
        }

        string configured = Environment.GetEnvironmentVariable("CSM_MASSDATA_LIBRARY");
        if (!string.IsNullOrEmpty(configured))
        {
            if (NativeLibrary.TryLoad(configured, out IntPtr configuredHandle))
            {
                return configuredHandle;
            }
            throw new DllNotFoundException($"CSM_MASSDATA_LIBRARY 指向的核心库无法加载：{configured}");
        }

        string[] names = NativeLibraryNames();
        string assemblyDirectory = Path.GetDirectoryName(assembly.Location);
        foreach (string directory in new[] { AppContext.BaseDirectory, assemblyDirectory })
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
#endif

    private static string[] NativeLibraryNames()
    {
        string tag = Environment.Is64BitProcess
            ? (RuntimeInformation.ProcessArchitecture.ToString() == "Arm64" ? "arm64" : "x64")
            : "x86";
        return RuntimeInformation.IsOSPlatform(OSPlatform.Windows)
            ? new[] { $"csm_massdata.{tag}.dll" }
            : new[] { $"libcsm_massdata.{tag}.so", $"libcsm_massdata.{tag}.so.1" };
    }

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern uint CSM_MassDataGetAbiVersion();

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern int CSM_ConvertMassDataToArgumentWithDataType(
        byte[] data,
        UIntPtr dataSize,
        byte[] dataType,
        [In, Out] byte[] argument,
        UIntPtr argumentCap);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern int CSM_MassDataResolveArgument(
        byte[] argument,
        out UIntPtr dataSize,
        IntPtr isSimulated);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern int CSM_ConvertArgumentToMassData(
        byte[] argument,
        [In, Out] byte[] data,
        UIntPtr dataCap,
        out UIntPtr dataSize);

    [DllImport(LibraryName, CallingConvention = CallingConvention.Cdecl, ExactSpelling = true)]
    private static extern int CSM_MassDataDataTypeString(
        byte[] argument,
        IntPtr argumentDup,
        UIntPtr argumentDupCap,
        [In, Out] byte[] dataType,
        UIntPtr dataTypeCap);

    /// <summary>
    /// 生成一帧正弦波写入共享区域，返回带 DataType:1D DBL 的 MassData 参数。
    /// </summary>
    public static string GenerateSineMassData(
        int sampleCount,
        double sampleRate,
        double frequency,
        double amplitude,
        double offset,
        double phase)
    {
        ValidateSineParameters(sampleCount, sampleRate, frequency, amplitude, offset, phase);
        long byteCount = sizeof(int) + (long)sampleCount * sizeof(double);
        if (byteCount > int.MaxValue)
        {
            throw new CsmFeatureException(InvalidArgument, "波形字节数超出当前运行时数组上限。");
        }

        byte[] raw = new byte[(int)byteCount];
        raw[0] = (byte)((uint)sampleCount >> 24);
        raw[1] = (byte)((uint)sampleCount >> 16);
        raw[2] = (byte)((uint)sampleCount >> 8);
        raw[3] = (byte)sampleCount;
        double omega = 2.0 * Math.PI * frequency / sampleRate;
        for (int i = 0; i < sampleCount; ++i)
        {
            double value = offset + amplitude * Math.Sin(omega * i + phase);
            ulong bits = unchecked((ulong)BitConverter.DoubleToInt64Bits(value));
            for (int byteIndex = 0; byteIndex < sizeof(double); ++byteIndex)
            {
                raw[sizeof(int) + i * sizeof(double) + byteIndex] =
                    (byte)(bits >> (8 * (sizeof(double) - byteIndex - 1)));
            }
        }

        EnsureAbiVersion();

        byte[] dataType = Encoding.UTF8.GetBytes(DataType + "\0");
        byte[] argument = new byte[MaxArgumentLength];
        int status = CSM_ConvertMassDataToArgumentWithDataType(
            raw,
            new UIntPtr((ulong)raw.Length),
            dataType,
            argument,
            new UIntPtr((ulong)argument.Length));
        ThrowIfError(status, "生成 MassData 参数失败");
        return DecodeUtf8(argument);
    }

    /// <summary>
    /// 从 MassData 参数读取 1D DBL 波形并计算正弦波参数与 RMS 残差。
    /// 返回 [amplitude, frequency, phase, offset, residual]。
    /// </summary>
    public static double[] VerifySineMassData(string argument, double sampleRate)
    {
        if (argument == null)
        {
            throw new CsmFeatureException(InvalidArgument, "argument 不能为 null。");
        }
        if (argument.IndexOf('\0') >= 0)
        {
            throw new CsmFeatureException(ParseError, "argument 包含 NUL 字符。");
        }
        if (!IsFinite(sampleRate) || sampleRate <= 0.0)
        {
            throw new CsmFeatureException(InvalidArgument, "sampleRate 必须为正的有限值。");
        }

        EnsureAbiVersion();
        byte[] argumentBytes = Encoding.UTF8.GetBytes(argument + "\0");
        byte[] dataTypeBytes = new byte[MaxDataTypeLength];
        int status = CSM_MassDataDataTypeString(
            argumentBytes,
            IntPtr.Zero,
            new UIntPtr(0),
            dataTypeBytes,
            new UIntPtr((ulong)dataTypeBytes.Length));
        ThrowIfError(status, "解析 MassData DataType 失败");
        string dataType = DecodeUtf8(dataTypeBytes);
        if (dataType.Length > 0 && !string.Equals(dataType, DataType, StringComparison.Ordinal))
        {
            throw new CsmFeatureException(ParseError, $"MassData DataType 不是 {DataType}：{dataType}");
        }

        UIntPtr size;
        status = CSM_MassDataResolveArgument(argumentBytes, out size, IntPtr.Zero);
        ThrowIfError(status, "解析 MassData 参数失败");
        ulong sizeValue = (ulong)size;
        if (sizeValue < sizeof(int) + (ulong)MinSamples * sizeof(double) ||
            ((sizeValue - sizeof(int)) % sizeof(double)) != 0)
        {
            throw new CsmFeatureException(ParseError, "MassData 数据不是有效的 1D DBL 波形。");
        }
        if (sizeValue > (ulong)int.MaxValue)
        {
            throw new CsmFeatureException(ParseError, "MassData 数据超出当前运行时数组上限。");
        }

        byte[] raw = new byte[(int)sizeValue];
        UIntPtr copied;
        status = CSM_ConvertArgumentToMassData(argumentBytes, raw, size, out copied);
        ThrowIfError(status, "读取 MassData 数据失败");
        if ((ulong)copied != sizeValue)
        {
            throw new CsmFeatureException(Overwritten, "读取期间 MassData 数据大小发生变化。");
        }

        uint encodedCount = ((uint)raw[0] << 24) | ((uint)raw[1] << 16) |
                            ((uint)raw[2] << 8) | raw[3];
        int count = (int)((sizeValue - sizeof(int)) / sizeof(double));
        if (encodedCount != (uint)count)
        {
            throw new CsmFeatureException(ParseError, "MassData 数组长度与数据不匹配。");
        }
        double[] values = new double[count];
        for (int i = 0; i < count; ++i)
        {
            ulong bits = 0;
            for (int byteIndex = 0; byteIndex < sizeof(double); ++byteIndex)
            {
                bits = (bits << 8) | raw[sizeof(int) + i * sizeof(double) + byteIndex];
            }
            values[i] = BitConverter.Int64BitsToDouble(unchecked((long)bits));
            if (!IsFinite(values[i]))
            {
                throw new CsmFeatureException(ParseError, "MassData 波形包含非有限值。");
            }
        }

        double omega = EstimateSineOmega(values);
        double offsetValue;
        double cosCoeff;
        double sinCoeff;
        double sse;
        SolveSineFit(values, omega, out offsetValue, out cosCoeff, out sinCoeff, out sse);
        double amplitude = Math.Sqrt(cosCoeff * cosCoeff + sinCoeff * sinCoeff);
        double phase = Math.Atan2(cosCoeff, sinCoeff);
        double frequency = omega * sampleRate / (2.0 * Math.PI);
        double residual = Math.Sqrt(sse / count);
        return new[] { amplitude, frequency, phase, offsetValue, residual };
    }

    private static void ValidateSineParameters(
        int sampleCount,
        double sampleRate,
        double frequency,
        double amplitude,
        double offset,
        double phase)
    {
        if (sampleCount < MinSamples)
        {
            throw new CsmFeatureException(InvalidArgument, "sampleCount 至少为 4。");
        }
        if (!IsFinite(sampleRate) || sampleRate <= 0.0)
        {
            throw new CsmFeatureException(InvalidArgument, "sampleRate 必须为正的有限值。");
        }
        if (!IsFinite(frequency) || frequency <= 0.0 || frequency >= sampleRate * 0.5)
        {
            throw new CsmFeatureException(InvalidArgument, "frequency 必须满足 0 < frequency < sampleRate / 2。");
        }
        if (!IsFinite(amplitude) || amplitude < 0.0 ||
            !IsFinite(offset) || !IsFinite(phase))
        {
            throw new CsmFeatureException(InvalidArgument, "amplitude/offset/phase 必须为有效有限值。");
        }
    }

    // 对纯正弦采样序列，y[i-1]+y[i+1] = 2*cos(omega)*y[i] + 常数；
    // 用一元线性回归的斜率估计 2*cos(omega)。
    private static double EstimateSineOmega(double[] data)
    {
        int count = data.Length;
        int pairs = count - 2;
        double sumY = 0.0;
        double sumNeighbor = 0.0;
        double sumYY = 0.0;
        double sumYNeighbor = 0.0;
        for (int i = 1; i + 1 < count; ++i)
        {
            double y = data[i];
            double neighbor = data[i - 1] + data[i + 1];
            sumY += y;
            sumNeighbor += neighbor;
            sumYY += y * y;
            sumYNeighbor += y * neighbor;
        }

        double denominator = pairs * sumYY - sumY * sumY;
        if (!IsFinite(denominator) || denominator <= 1e-18)
        {
            throw new CsmFeatureException(ParseError, "无法从波形估算频率：信号无有效振荡。");
        }
        double slope = (pairs * sumYNeighbor - sumY * sumNeighbor) / denominator;
        double cosOmega = slope * 0.5;
        if (cosOmega > 1.0)
        {
            cosOmega = 1.0;
        }
        else if (cosOmega < -1.0)
        {
            cosOmega = -1.0;
        }
        double omega = Math.Acos(cosOmega);
        if (!IsFinite(omega) || omega <= 1e-9 || omega >= Math.PI - 1e-9)
        {
            throw new CsmFeatureException(ParseError, "估算得到的频率超出有效范围。");
        }
        return omega;
    }

    private static void SolveSineFit(
        double[] data,
        double omega,
        out double offset,
        out double cosCoeff,
        out double sinCoeff,
        out double sse)
    {
        int count = data.Length;
        double sumCos = 0.0;
        double sumSin = 0.0;
        double sumCosCos = 0.0;
        double sumSinSin = 0.0;
        double sumCosSin = 0.0;
        double sumY = 0.0;
        double sumYCos = 0.0;
        double sumYSin = 0.0;
        for (int i = 0; i < count; ++i)
        {
            double angle = omega * i;
            double c = Math.Cos(angle);
            double s = Math.Sin(angle);
            double y = data[i];
            sumCos += c;
            sumSin += s;
            sumCosCos += c * c;
            sumSinSin += s * s;
            sumCosSin += c * s;
            sumY += y;
            sumYCos += y * c;
            sumYSin += y * s;
        }

        double[,] matrix =
        {
            { count, sumCos, sumSin, sumY },
            { sumCos, sumCosCos, sumCosSin, sumYCos },
            { sumSin, sumCosSin, sumSinSin, sumYSin },
        };
        for (int col = 0; col < 3; ++col)
        {
            int pivot = col;
            for (int row = col + 1; row < 3; ++row)
            {
                if (Math.Abs(matrix[row, col]) > Math.Abs(matrix[pivot, col]))
                {
                    pivot = row;
                }
            }
            if (Math.Abs(matrix[pivot, col]) < 1e-14)
            {
                throw new CsmFeatureException(ParseError, "正弦拟合矩阵不可逆。");
            }
            if (pivot != col)
            {
                for (int j = col; j < 4; ++j)
                {
                    double tmp = matrix[col, j];
                    matrix[col, j] = matrix[pivot, j];
                    matrix[pivot, j] = tmp;
                }
            }
            for (int row = col + 1; row < 3; ++row)
            {
                double factor = matrix[row, col] / matrix[col, col];
                for (int j = col; j < 4; ++j)
                {
                    matrix[row, j] -= factor * matrix[col, j];
                }
            }
        }

        double[] solution = new double[3];
        for (int row = 2; row >= 0; --row)
        {
            double value = matrix[row, 3];
            for (int col = row + 1; col < 3; ++col)
            {
                value -= matrix[row, col] * solution[col];
            }
            solution[row] = value / matrix[row, row];
        }

        double sumSquared = 0.0;
        for (int i = 0; i < count; ++i)
        {
            double angle = omega * i;
            double fit = solution[0] + solution[1] * Math.Cos(angle) +
                         solution[2] * Math.Sin(angle);
            double diff = data[i] - fit;
            sumSquared += diff * diff;
        }
        offset = solution[0];
        cosCoeff = solution[1];
        sinCoeff = solution[2];
        sse = sumSquared;
    }

    private static void EnsureAbiVersion()
    {
        if (abiChecked)
        {
            return;
        }
        lock (AbiLock)
        {
            if (abiChecked)
            {
                return;
            }
            uint version = CSM_MassDataGetAbiVersion();
            if (version != AbiVersion)
            {
                throw new CsmFeatureException(
                    AbiMismatch,
                    $"csm_massdata ABI 版本不匹配：{version}，期望 {AbiVersion}。");
            }
            abiChecked = true;
        }
    }

    private static void ThrowIfError(int status, string action)
    {
        if (status != 0)
        {
            throw new CsmFeatureException(status, $"{action}，状态码 {status}。");
        }
    }

    private static bool IsFinite(double value)
    {
        return !double.IsNaN(value) && !double.IsInfinity(value);
    }

    private static string DecodeUtf8(byte[] buffer)
    {
        int length = Array.IndexOf(buffer, (byte)0);
        if (length < 0)
        {
            length = buffer.Length;
        }
        return Encoding.UTF8.GetString(buffer, 0, length);
    }
}
