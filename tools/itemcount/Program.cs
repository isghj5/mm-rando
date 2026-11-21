using System;
using System.Linq;
using System.Reflection;

var baseDir = AppContext.BaseDirectory;
AppDomain.CurrentDomain.AssemblyResolve += (s, args) =>
{
    var p = System.IO.Path.Combine(baseDir, args.Name.Split(',')[0] + ".dll");
    return System.IO.File.Exists(p) ? Assembly.LoadFrom(p) : null;
};
var asm = Assembly.LoadFrom(System.IO.Path.Combine(baseDir, "MMR.Randomizer.dll"));
var t = asm.GetType("MMR.Randomizer.Utils.ItemUtils");
foreach (var name in new[] { "AllLocations", "CustomStartingItems" })
{
    var m = t.GetMethods(BindingFlags.Public | BindingFlags.Static).First(x => x.Name == name && x.GetParameters().Length == 0);
    var items = ((System.Collections.IEnumerable)m.Invoke(null, Array.Empty<object>())).Cast<object>().ToList();
    Console.WriteLine($"{name} count: {items.Count} groups: {(int)Math.Ceiling(items.Count / 32.0)}");
}
