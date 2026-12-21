using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;

namespace C64MarkdownServer
{
    internal static class Program
    {
        private const byte CMD_PING = 0x01;
        private const byte CMD_LIST = 0x02;
        private const byte CMD_GET  = 0x03;
        private const byte CMD_PUT  = 0x04;

        private const byte ACK_BYTE = 0x06;
        private const byte NAK_BYTE = 0x15;

        private static int Main(string[] args)
        {
            string baseDir = AppDomain.CurrentDomain.BaseDirectory;
            string sharedDir = Path.GetFullPath(Path.Combine(baseDir, @"..\server\sample_docs"));
            int port = 25232;

            if (args.Length >= 1 && !string.IsNullOrWhiteSpace(args[0]))
            {
                sharedDir = Path.GetFullPath(args[0]);
            }
            if (args.Length >= 2)
            {
                int.TryParse(args[1], out port);
            }

            Directory.CreateDirectory(sharedDir);

            Console.ForegroundColor = ConsoleColor.Green;
            Console.WriteLine("==========================================================");
            Console.WriteLine(" C64-MD Windows 11 Markdown File Server (Native .NET TCP)");
            Console.ForegroundColor = ConsoleColor.Cyan;
            Console.WriteLine(" Listening on : 127.0.0.1:" + port);
            Console.WriteLine(" Shared Folder: " + sharedDir);
            Console.ForegroundColor = ConsoleColor.Green;
            Console.WriteLine("==========================================================");
            Console.ResetColor();

            TcpListener listener = new TcpListener(IPAddress.Loopback, port);
            listener.Start();

            while (true)
            {
                Console.ForegroundColor = ConsoleColor.DarkGray;
                Console.WriteLine("[SERVER] Waiting for VICE C64 connection on 127.0.0.1:" + port + "...");
                Console.ResetColor();

                using (TcpClient client = listener.AcceptTcpClient())
                {
                    client.NoDelay = true;
                    Console.ForegroundColor = ConsoleColor.Green;
                    Console.WriteLine("[SERVER] VICE C64 connected from " + client.Client.RemoteEndPoint + "!");
                    Console.ResetColor();

                    try
                    {
                        using (NetworkStream stream = client.GetStream())
                        {
                            HandleClient(stream, sharedDir);
                        }
                    }
                    catch (Exception ex)
                    {
                        Console.ForegroundColor = ConsoleColor.DarkYellow;
                        Console.WriteLine("[SERVER] Connection closed: " + ex.Message);
                        Console.ResetColor();
                    }
                }
            }
        }

        private static byte[] ReadExact(NetworkStream stream, int count, int timeoutMs)
        {
            stream.ReadTimeout = timeoutMs;
            byte[] buf = new byte[count];
            int offset = 0;
            while (offset < count)
            {
                try
                {
                    int read = stream.Read(buf, offset, count - offset);
                    if (read <= 0) return null;
                    offset += read;
                }
                catch
                {
                    return null;
                }
            }
            return buf;
        }

        private static void SendByte(NetworkStream stream, byte b)
        {
            stream.WriteByte(b);
            stream.Flush();
        }

        private static bool SendByteWithAck(NetworkStream stream, byte b)
        {
            stream.WriteByte(b);
            stream.Flush();
            byte[] ack = ReadExact(stream, 1, 5000);
            return ack != null && ack[0] == ACK_BYTE;
        }

        private static bool SendBytesWithAck(NetworkStream stream, byte[] bytes, int count)
        {
            for (int i = 0; i < count; i++)
            {
                if (!SendByteWithAck(stream, bytes[i])) return false;
            }
            return true;
        }

        private static string SanitizeFileName(string name)
        {
            string baseName = Path.GetFileName((name ?? "").Trim());
            return string.IsNullOrWhiteSpace(baseName) ? "untitled.md" : baseName;
        }

        private static List<string> NormalizeAndSplitLines(string rawText)
        {
            string clean = rawText.Replace("\r\n", "\n").Replace("\r", "\n")
                .Replace("\u2022", "*")
                .Replace("\u00B0", " deg")
                .Replace("\u2014", "--")
                .Replace("\u2013", "-")
                .Replace("\u2018", "'")
                .Replace("\u2019", "'")
                .Replace("\u201C", "\"")
                .Replace("\u201D", "\"")
                .Replace("\u2026", "...");

            if (clean.EndsWith("\n"))
            {
                clean = clean.Substring(0, clean.Length - 1);
            }
            string[] rawLines = clean.Split('\n');
            List<string> result = new List<string>(rawLines.Length + 16);
            foreach (string line in rawLines)
            {
                string s = line;
                while (s.Length > 254)
                {
                    int cut = s.LastIndexOf(' ', 250);
                    if (cut <= 0) cut = 250;
                    result.Add(s.Substring(0, cut));
                    s = s.Substring(cut).TrimStart(' ');
                }
                result.Add(s);
                if (result.Count >= 2048) break;
            }
            return result;
        }

        private static void HandleClient(NetworkStream stream, string sharedDir)
        {
            while (true)
            {
                byte[] b1 = ReadExact(stream, 1, 600000);
                if (b1 == null) break;
                if (b1[0] != 0x4D) continue; // 'M'

                byte[] b2 = ReadExact(stream, 1, 2000);
                if (b2 == null || b2[0] != 0x44) continue; // 'D'

                byte[] hdr = ReadExact(stream, 2, 2000);
                if (hdr == null) break;
                byte cmd = hdr[0];
                int nameLen = hdr[1];

                string fileName = "";
                if (nameLen > 0)
                {
                    byte[] nameBytes = ReadExact(stream, nameLen, 3000);
                    if (nameBytes == null) break;
                    fileName = Encoding.ASCII.GetString(nameBytes);
                }

                if (cmd == CMD_PING)
                {
                    Console.ForegroundColor = ConsoleColor.Yellow;
                    Console.WriteLine("[PING] C64 pinged server -> replying ACK");
                    Console.ResetColor();
                    SendByte(stream, ACK_BYTE);
                }
                else if (cmd == CMD_LIST)
                {
                    string[] allFiles = Directory.GetFiles(sharedDir);
                    List<string> mdFiles = new List<string>();
                    foreach (string f in allFiles)
                    {
                        string ext = Path.GetExtension(f).ToLowerInvariant();
                        if (ext == ".md" || ext == ".txt" || ext == ".markdown")
                        {
                            mdFiles.Add(Path.GetFileName(f));
                            if (mdFiles.Count >= 18) break;
                        }
                    }

                    Console.ForegroundColor = ConsoleColor.Cyan;
                    Console.WriteLine("[LIST] Sending " + mdFiles.Count + " Markdown filenames to C64...");
                    Console.ResetColor();

                    if (!SendByteWithAck(stream, ACK_BYTE)) continue;
                    if (!SendByteWithAck(stream, (byte)mdFiles.Count)) continue;

                    foreach (string name in mdFiles)
                    {
                        byte[] fBytes = Encoding.ASCII.GetBytes(name);
                        int len = Math.Min(46, fBytes.Length);
                        if (!SendByteWithAck(stream, (byte)len)) break;
                        if (!SendBytesWithAck(stream, fBytes, len)) break;
                    }

                    Console.ForegroundColor = ConsoleColor.Cyan;
                    Console.WriteLine("[LIST] Completed directory listing.");
                    Console.ResetColor();
                }
                else if (cmd == CMD_GET)
                {
                    string safeName = SanitizeFileName(fileName);
                    string fullPath = Path.Combine(sharedDir, safeName);
                    if (!File.Exists(fullPath) && !safeName.EndsWith(".md", StringComparison.OrdinalIgnoreCase))
                    {
                        string tryMd = Path.Combine(sharedDir, safeName + ".md");
                        if (File.Exists(tryMd))
                        {
                            safeName += ".md";
                            fullPath = tryMd;
                        }
                    }

                    if (!File.Exists(fullPath))
                    {
                        Console.ForegroundColor = ConsoleColor.Red;
                        Console.WriteLine("[GET] File not found: " + safeName);
                        Console.ResetColor();
                        SendByte(stream, NAK_BYTE);
                        continue;
                    }

                    string rawText = File.ReadAllText(fullPath, Encoding.UTF8);
                    List<string> lines = NormalizeAndSplitLines(rawText);

                    Console.ForegroundColor = ConsoleColor.Green;
                    Console.WriteLine("[GET] Streaming '" + safeName + "' (" + lines.Count + " lines) to C64 REU...");
                    Console.ResetColor();

                    byte countLo = (byte)(lines.Count & 0xFF);
                    byte countHi = (byte)((lines.Count >> 8) & 0xFF);
                    if (!SendByteWithAck(stream, ACK_BYTE)) continue;
                    if (!SendByteWithAck(stream, countLo)) continue;
                    if (!SendByteWithAck(stream, countHi)) continue;

                    bool transferOk = true;
                    foreach (string line in lines)
                    {
                        byte[] asciiBytes = Encoding.ASCII.GetBytes(line);
                        int llen = Math.Min(254, asciiBytes.Length);
                        byte csum = (byte)llen;
                        byte[] pkt = new byte[llen + 2];
                        pkt[0] = (byte)llen;
                        for (int i = 0; i < llen; i++)
                        {
                            byte b = asciiBytes[i];
                            pkt[i + 1] = b;
                            csum ^= b;
                        }
                        pkt[llen + 1] = csum;

                        bool sentLine = false;
                        for (int attempt = 0; attempt < 5; attempt++)
                        {
                            stream.Write(pkt, 0, pkt.Length);
                            stream.Flush();
                            byte[] resp = ReadExact(stream, 1, 5000);
                            if (resp == null)
                            {
                                Console.WriteLine("[DEBUG] Timeout waiting for ACK on line len=" + llen + " attempt=" + attempt);
                                break;
                            }
                            if (resp[0] == ACK_BYTE)
                            {
                                sentLine = true;
                                break;
                            }
                            Console.WriteLine("[DEBUG] Got non-ACK 0x" + resp[0].ToString("X2") + " on line len=" + llen + " attempt=" + attempt);
                            Thread.Sleep(5);
                        }
                        if (!sentLine)
                        {
                            transferOk = false;
                            break;
                        }
                    }

                    Console.ForegroundColor = transferOk ? ConsoleColor.Green : ConsoleColor.Red;
                    Console.WriteLine(transferOk
                        ? "[GET] Completed transfer of '" + safeName + "' (" + lines.Count + " lines)."
                        : "[GET] Transfer interrupted for '" + safeName + "'.");
                    Console.ResetColor();
                }
                else if (cmd == CMD_PUT)
                {
                    string safeName = SanitizeFileName(fileName);
                    string fullPath = Path.Combine(sharedDir, safeName);
                    if (!File.Exists(fullPath) && !Path.HasExtension(safeName))
                    {
                        safeName += ".md";
                        fullPath = Path.Combine(sharedDir, safeName);
                    }
                    Console.ForegroundColor = ConsoleColor.Cyan;
                    Console.WriteLine("[PUT] Receiving '" + safeName + "' from C64...");
                    Console.ResetColor();

                    SendByte(stream, ACK_BYTE);
                    byte[] cntBytes = ReadExact(stream, 2, 5000);
                    if (cntBytes == null) break;
                    int totalLines = cntBytes[0] | (cntBytes[1] << 8);
                    SendByte(stream, ACK_BYTE);

                    List<string> outLines = new List<string>(totalLines);
                    for (int idx = 0; idx < totalLines; idx++)
                    {
                        byte[] lenBuf = ReadExact(stream, 1, 5000);
                        if (lenBuf == null) break;
                        int llen = lenBuf[0];
                        string lineStr = "";
                        if (llen > 0)
                        {
                            byte[] lineBytes = ReadExact(stream, llen, 5000);
                            if (lineBytes == null) break;
                            lineStr = Encoding.ASCII.GetString(lineBytes);
                        }
                        byte[] csumBuf = ReadExact(stream, 1, 5000);
                        if (csumBuf == null) break;
                        outLines.Add(lineStr);
                        SendByte(stream, ACK_BYTE);
                    }

                    string finalContent = string.Join("\n", outLines) + "\n";
                    File.WriteAllText(fullPath, finalContent, new UTF8Encoding(false));
                    Console.ForegroundColor = ConsoleColor.Green;
                    Console.WriteLine("[PUT] Saved '" + fullPath + "' (" + outLines.Count + " lines)!");
                    Console.ResetColor();
                }
            }
        }
    }
}
