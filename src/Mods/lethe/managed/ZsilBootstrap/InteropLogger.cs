using System;
using Microsoft.Extensions.Logging;

namespace ZsilBootstrap
{
    internal sealed class ZsilInteropLogger : ILogger
    {
        public IDisposable BeginScope<TState>(TState state) => null;

        public bool IsEnabled(LogLevel logLevel) => logLevel >= LogLevel.Warning && logLevel != LogLevel.None;

        public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception exception, Func<TState, Exception, string> formatter)
        {
            if (!IsEnabled(logLevel)) return;
            Console.WriteLine("[Il2CppInterop] " + logLevel + ": " + formatter(state, exception) + (exception != null ? " " + exception : ""));
        }
    }
}
