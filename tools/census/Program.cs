// Writes the census of the game's files (issue #72) as JSON lines, deciding nothing: every placed
// actor that holds or gives something, every article, and every data table that names an article.
// tools/census.py reads the result. For the tracker's maps (#129) it also writes the in-game map's
// meshes and the placed doors, ladders and mist walls; tools/radar_map.py draws them. Checked on
// Steam 1.53.93354.
//
// Usage: dotnet run --project tools/census -- <Paks folder> <output folder>

using CUE4Parse.FileProvider;
using CUE4Parse.UE4.Assets.Exports;
using CUE4Parse.UE4.Assets.Exports.Engine;
using CUE4Parse.UE4.Assets.Exports.Internationalization;
using CUE4Parse.UE4.Assets.Exports.StaticMesh;
using CUE4Parse.UE4.Assets.Objects;
using CUE4Parse.UE4.Localization;
using CUE4Parse.UE4.Objects.Core.i18N;
using CUE4Parse.UE4.Objects.Core.Math;
using CUE4Parse.UE4.Objects.UObject;
using CUE4Parse.UE4.Versions;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace Census;

/// <summary>Reads the paks and writes actors.jsonl, articles.jsonl, tables.jsonl, radar.jsonl,
/// features.jsonl and manifest.json.</summary>
public static class Program {
  // The native classes whose placed instances the census lists (the SDK's Extensions module):
  // ground items (AFieldTriggerItemBase, with AFTLostExp, the haze a death leaves), chests
  // (AChestBase, AItemChestBase), boss areas and Mistles (ACheckPointBase).
  private static readonly HashSet<string> _placedBases = [
    "FieldTriggerItemBase", "ChestBase", "ItemChestBase", "BossAreaBase", "CheckPointBase",
  ];

  // The native classes of the placed passages the tracker's maps show: doors (shortcuts among
  // them), ladders and mist walls (St02_Underpass_GameBP and _Enemy, checked by #129).
  private static readonly HashSet<string> _featureBases = [
    "SingleDoorBase", "LadderBase", "SlidingLadderBase", "MistWallBase",
  ];

  // The in-game map's meshes, one or more for each area (SM_Radar_AssetLayout_St02_01 to _06 for
  // the Underground), placed in the world's coordinates: the map screen draws them from above.
  private const string _radarMeshPrefix = "SM_Radar_AssetLayout_";

  // Properties that put an article in an actor, whatever its class.
  private static readonly string[] _articleProperties = [
    "ItemArticle", "SpawnItemInfos", "BossAreaRewards",
  ];

  // The English text: Game.locres, by namespace and key.
  private const string _englishText = "CodeVein/Content/Localization/Game/en/Game.locres";

  private static readonly Dictionary<string, List<string>> _classChains = [];
  private static readonly Dictionary<string, List<JObject>> _classDefaults = [];
  private static readonly Dictionary<(string, string), string> _english = [];
  private static readonly Dictionary<string, string?> _stringTableNamespaces = [];

  // A property the object stores replaces its class default's, arrays included.
  private static readonly JsonMergeSettings _mergeReplace = new() {
    MergeArrayHandling = MergeArrayHandling.Replace,
  };

  private static DefaultFileProvider? _provider;

  public static int Main(string[] args) {
    if (args.Length != 2 || !Directory.Exists(args[0])) {
      Console.Error.WriteLine("usage: Census <Paks folder> <output folder>");
      return 2;
    }
    try {
      return Run(args[0], args[1]);
    } catch (IOException e) {
      Console.Error.WriteLine($"Census: {e.Message}");
      return 1;
    } catch (UnauthorizedAccessException e) {
      Console.Error.WriteLine($"Census: {e.Message}");
      return 1;
    }
  }

  private static int Run(string paks, string output) {
    var provider = new DefaultFileProvider(
        paks, SearchOption.TopDirectoryOnly, new VersionContainer(EGame.GAME_CodeVein));
    provider.Initialize();
    provider.Mount();
    if (!provider.Files.ContainsKey(_englishText)) {
      Console.Error.WriteLine($"Census: {paks} has no {_englishText}: is it Code Vein's Paks " +
                              "folder?");
      return 2;
    }
    Directory.CreateDirectory(output);
    _provider = provider;
    ReadEnglish(provider);

    // A file in a base pak and its _P patch pak is listed twice; loading it gives the patch's.
    var paths = provider.Files.Keys.Distinct(StringComparer.OrdinalIgnoreCase)
        .Order(StringComparer.Ordinal).ToList();
    var failures = new List<string>();

    var maps = paths.Where(p => p.EndsWith(".umap", StringComparison.Ordinal)).ToList();
    var actors = WriteLines(Path.Combine(output, "actors.jsonl"), maps, provider, failures,
                            ActorsOf);
    var assets = paths.Where(p => IsNamed(p, "DA_")).ToList();
    var articles = WriteLines(Path.Combine(output, "articles.jsonl"), assets, provider, failures,
                              ArticlesOf);
    var tableAssets = paths.Where(p => IsNamed(p, "DT_")).ToList();
    var tables = WriteLines(Path.Combine(output, "tables.jsonl"), tableAssets, provider,
                            failures, TablesOf);
    var radarAssets = paths.Where(p => IsNamed(p, _radarMeshPrefix)).ToList();
    var radar = WriteLines(Path.Combine(output, "radar.jsonl"), radarAssets, provider, failures,
                           RadarMeshesOf);
    var features = WriteLines(Path.Combine(output, "features.jsonl"), maps, provider, failures,
                              FeaturesOf);

    var manifest = new JObject {
      ["files"] = paths.Count,
      ["maps"] = maps.Count,
      ["actors"] = actors,
      ["article_assets"] = assets.Count,
      ["articles"] = articles,
      ["table_assets"] = tableAssets.Count,
      ["tables"] = tables,
      ["radar_meshes"] = radar,
      ["features"] = features,
      ["failures"] = new JArray(failures),
    };
    File.WriteAllText(Path.Combine(output, "manifest.json"), manifest.ToString());
    Console.WriteLine($"{maps.Count} maps: {actors} actors; {articles} articles; {tables} " +
                      $"tables; {radar} radar meshes; {features} features; {failures.Count} failures");
    return 0;
  }

  private static bool IsNamed(string path, string prefix) {
    return path.EndsWith(".uasset", StringComparison.Ordinal) && !path.Contains("/L10N/") &&
           Path.GetFileName(path).StartsWith(prefix, StringComparison.Ordinal);
  }

  /// <summary>Writes one line for each record that reading each package gives; a package that
  /// fails to read is listed in failures.</summary>
  private static int WriteLines(string file, List<string> packages, DefaultFileProvider provider,
                                List<string> failures,
                                Func<string, IEnumerable<UObject>, IEnumerable<JObject>> read) {
    using var writer = new StreamWriter(file);
    var count = 0;
    foreach (var path in packages) {
      try {
        var exports = provider.LoadPackage(path).GetExports();
        foreach (var record in read(path, exports)) {
          writer.WriteLine(record.ToString(Formatting.None));
          count++;
        }
      } catch (Exception e) {
        var frame = e.StackTrace?.Split('\n')[0].Trim();
        failures.Add($"{path}: {e.GetType().Name}: {e.Message} {frame}");
      }
    }
    return count;
  }

  private static IEnumerable<JObject> ActorsOf(string path, IEnumerable<UObject> exports) {
    var all = exports.ToList();
    var drops = DropsByActor(all);
    foreach (var export in all) {
      if (export.Outer?.Class?.Name.Text != "Level") {
        continue;
      }
      var chain = ClassChain(export);
      var properties = PropertiesOf(export);
      var holdsArticle = _articleProperties.Any(properties.ContainsKey);
      var dropList = drops.GetValueOrDefault(export.GetPathName());
      // A drop given once, behind its own progress symbol, is a location; the rest of a drop list
      // is a weighted pool.
      var dropsOnce = dropList?.Any(d => !string.IsNullOrEmpty(
          d["DropProgressSymbol"]?.ToString())) ?? false;
      if (!holdsArticle && !dropsOnce && !chain.Any(_placedBases.Contains)) {
        continue;
      }
      var record = new JObject {
        ["map"] = path,
        ["level"] = export.Outer.Name.Text,
        ["actor"] = export.Name,
        ["classes"] = new JArray(chain),
        ["location"] = LocationOf(export),
        ["properties"] = properties,
        ["own_properties"] = new JArray(OwnProperties(export)),
      };
      if (dropList != null) {
        record["drops"] = dropList;
      }
      yield return record;
    }
  }

  /// <summary>The placed doors, ladders and mist walls, with where the root component is and
  /// how it is turned (relative to the parent it is attached to, if any).</summary>
  private static IEnumerable<JObject> FeaturesOf(string path, IEnumerable<UObject> exports) {
    foreach (var export in exports) {
      if (export.Outer?.Class?.Name.Text != "Level") {
        continue;
      }
      var chain = ClassChain(export);
      if (!chain.Any(_featureBases.Contains)) {
        continue;
      }
      var root = RootOf(export);
      var rotation = root?.GetOrDefault<FRotator>("RelativeRotation") ?? new FRotator();
      yield return new JObject {
        ["map"] = path,
        ["level"] = export.Outer.Name.Text,
        ["actor"] = export.Name,
        ["classes"] = new JArray(chain),
        ["location"] = LocationOf(export),
        ["rotation"] = new JArray(rotation.Pitch, rotation.Yaw, rotation.Roll),
        ["attached"] = root?.GetOrDefault<FPackageIndex>("AttachParent") is { IsNull: false },
      };
    }
  }

  /// <summary>Each static mesh's first level of detail as triangles, three corners of X, Y and Z
  /// each, in the order its index buffer gives them.</summary>
  private static IEnumerable<JObject> RadarMeshesOf(string path, IEnumerable<UObject> exports) {
    foreach (var mesh in exports.OfType<UStaticMesh>()) {
      var lod = mesh.RenderData?.LODs?.FirstOrDefault();
      if (lod?.PositionVertexBuffer == null || lod.IndexBuffer == null) {
        continue;
      }
      var vertices = lod.PositionVertexBuffer.Verts;
      var triangles = new JArray();
      for (var i = 0; i + 2 < lod.IndexBuffer.Length; i += 3) {
        var corners = new JArray();
        for (var corner = 0; corner < 3; corner++) {
          var vertex = vertices[lod.IndexBuffer[i + corner]];
          corners.Add(new JArray(vertex.X, vertex.Y, vertex.Z));
        }
        triangles.Add(corners);
      }
      yield return new JObject {
        ["asset"] = path,
        ["object"] = mesh.Name,
        ["triangles"] = triangles,
      };
    }
  }

  /// <summary>The drop list (DropItemInfos) that each placed actor's DropItemComponent stores in
  /// the map, by the actor's path. A list the map doesn't override is its class's: on Steam
  /// 1.53.93354 no class's list has a DropProgressSymbol.</summary>
  private static Dictionary<string, JArray> DropsByActor(List<UObject> exports) {
    var found = new Dictionary<string, JArray>();
    foreach (var export in exports) {
      if (export.Class?.Name.Text != "DropItemComponent" ||
          export.Outer?.Outer?.Class?.Name.Text != "Level" ||
          SerializedProperties(export)["DropItemInfos"] is not JArray list) {
        continue;
      }
      found[export.Outer.GetPathName()] = list;
    }
    return found;
  }

  private static IEnumerable<JObject> ArticlesOf(string path, IEnumerable<UObject> exports) {
    foreach (var export in exports) {
      var chain = ClassChain(export);
      if (!chain.Any(c => c.EndsWith("ArticleBase", StringComparison.Ordinal))) {
        continue;
      }
      yield return new JObject {
        ["asset"] = path,
        ["object"] = export.Name,
        ["classes"] = new JArray(chain),
        ["name"] = EnglishName(export),
        ["properties"] = PropertiesOf(export),
      };
    }
  }

  private static IEnumerable<JObject> TablesOf(string path, IEnumerable<UObject> exports) {
    foreach (var export in exports.OfType<UDataTable>()) {
      var rows = new JObject();
      foreach (var (name, row) in export.RowMap) {
        rows[name.Text] = JToken.FromObject(row, JsonSerializer.Create());
      }
      var text = rows.ToString(Formatting.None);
      if (!text.Contains("Article", StringComparison.Ordinal)) {
        continue;
      }
      yield return new JObject {
        ["asset"] = path,
        ["object"] = export.Name,
        ["row_struct"] = export.RowStructName,
        ["rows"] = rows,
      };
    }
  }

  /// <summary>The object's class and its supers up to the first native class, most derived
  /// first, without the _C of a Blueprint class.</summary>
  private static List<string> ClassChain(UObject export) {
    var top = export.Class;
    if (top == null) {
      return [];
    }
    var key = top.GetPathName();
    if (_classChains.TryGetValue(key, out var known)) {
      return known;
    }
    var chain = new List<string>();
    for (var current = top; current != null && chain.Count < 64;) {
      var name = current.Name.Text;
      chain.Add(name.EndsWith("_C", StringComparison.Ordinal) ? name[..^2] : name);
      // A native class (UScriptClass) has no SuperStruct in the paks: the chain ends there.
      var type = current.TryLoad(out var loaded) ? loaded as UStruct : null;
      current = type?.SuperStruct is { IsNull: false } super ? super.ResolvedObject : null;
    }
    _classChains[key] = chain;
    return chain;
  }

  /// <summary>The object's properties as the game sees them: each Blueprint class default
  /// object's in the chain, most derived last, then the object's own. A package stores only the
  /// values that differ from the class default.</summary>
  private static JObject PropertiesOf(UObject export) {
    var merged = new JObject();
    foreach (var defaults in Enumerable.Reverse(ClassDefaults(export))) {
      merged.Merge(defaults, _mergeReplace);
    }
    merged.Merge(SerializedProperties(export), _mergeReplace);
    return merged;
  }

  private static IEnumerable<string> OwnProperties(UObject export) {
    return export.Properties.Select(p => p.Name.Text).Distinct();
  }

  private static JObject SerializedProperties(UObject export) {
    var json = JObject.FromObject(export, JsonSerializer.Create());
    return json["Properties"] as JObject ?? [];
  }

  /// <summary>The serialized properties of each class default object in the object's class
  /// chain, most derived first. Native classes have none in the paks.</summary>
  private static List<JObject> ClassDefaults(UObject export) {
    var top = export.Class;
    if (top == null) {
      return [];
    }
    var key = top.GetPathName();
    if (_classDefaults.TryGetValue(key, out var known)) {
      return known;
    }
    var found = new List<JObject>();
    for (var current = top; current != null && found.Count < 64;) {
      var type = current.TryLoad(out var loaded) ? loaded as UStruct : null;
      if (type is UClass { ClassDefaultObject: { IsNull: false } cdo } &&
          cdo.TryLoad(out var defaults)) {
        found.Add(SerializedProperties(defaults));
      }
      current = type?.SuperStruct is { IsNull: false } super ? super.ResolvedObject : null;
    }
    _classDefaults[key] = found;
    return found;
  }

  private static UObject? RootOf(UObject export) {
    var root = export.GetOrDefault<FPackageIndex>("RootComponent");
    return root != null && !root.IsNull && root.TryLoad(out var component) ? component : null;
  }

  private static JToken LocationOf(UObject export) {
    var root = RootOf(export);
    if (root == null) {
      return JValue.CreateNull();
    }
    var location = root.GetOrDefault<FVector>("RelativeLocation");
    return new JArray(location.X, location.Y, location.Z);
  }

  // CUE4Parse's LoadLocalization finds no culture in this game ("'en' is not a valid culture"),
  // so the English text is read from the locres itself.
  private static void ReadEnglish(DefaultFileProvider provider) {
    var resource = new FTextLocalizationResource(provider.CreateReader(_englishText));
    foreach (var (space, entries) in resource.Entries) {
      foreach (var (key, entry) in entries) {
        _english[(space.Str, key.Str)] = entry.LocalizedString;
      }
    }
  }

  /// <summary>The article's English name: its name is a string-table entry, localized under the
  /// table's namespace; the source text (Japanese) if the locres has none.</summary>
  private static string? EnglishName(UObject article) {
    var context = article.GetOrDefault<FStructFallback>("ArticleContext");
    var name = context?.GetOrDefault<FText>("Name");
    if (name?.TextHistory is not FTextHistory.StringTableEntry entry) {
      return name?.Text;
    }
    var space = StringTableNamespace(entry.TableId.Text);
    return space != null && _english.TryGetValue((space, entry.Key), out var text) ? text
                                                                                   : name.Text;
  }

  private static string? StringTableNamespace(string tableId) {
    if (_stringTableNamespaces.TryGetValue(tableId, out var known)) {
      return known;
    }
    // /Game/Path/Table.Table is CodeVein/Content/Path/Table.uasset.
    var package = "CodeVein/Content/" + tableId["/Game/".Length..].Split('.')[0];
    string? space = null;
    if (_provider!.TryLoadPackage(package, out var loaded)) {
      space = loaded.GetExports().OfType<UStringTable>().FirstOrDefault()?.StringTable
          .TableNamespace;
    }
    _stringTableNamespaces[tableId] = space;
    return space;
  }
}
