// Look things up in the running game.
//   -P '{"function": "TitleMenuUIComponent:RequestContinue"}'  its parameters (name, type, offset, size)
//   -P '{"class": "TitleMenuUIComponent"}'                     its live instances, and its functions
//   -P '{"object": "TitleMenuUIComponent", "props": true}'     the first instance's properties and values
//   -P '{"enum": "NetworkMode"}'                           enums whose name contains the text, with values
//   add "raw": true to dump the UFunction's bytes from 0x80
//   -P '{"names": "Continue"}'                                 functions whose name contains the text
/* exported main */
function main(params) {
  console.log(`addresses: ${JSON.stringify(ue.addresses)}`);
  if (params.function) {
    const f = ue.findFunction(params.function);
    if (!f) return console.log(`no function ${params.function}`);
    const L = ue.layout;
    console.log(
      `${params.function} at ${f}: flags ${f.add(L.funcFlags).readU32().toString(16)}, ` +
        `${f.add(L.funcNumParms).readU8()} parameters, ${f.add(L.funcParmsSize).readU16()} bytes, ` +
        `return at ${f.add(L.funcReturnOffset).readU16()}, native ${f.add(L.funcNative).readPointer()}`,
    );
    if (params.raw) console.log(hexdump(f.add(0x80), { length: 0x50, ansi: false }));
    for (const p of ue.properties(f)) {
      console.log(
        `  ${p.name}: ${p.type} at ${p.offset}, ${p.size} bytes, flags ${p.flags.toString(16)}`,
      );
    }
  }
  if (params.class) {
    const objs = ue.instances(params.class);
    console.log(`${objs.length} instance(s) of ${params.class}`);
    for (const o of objs.slice(0, 20)) console.log(`  ${o} ${ue.className(o)} ${ue.path(o)}`);
    const fns = [];
    for (const o of ue.objects()) {
      if (ue.className(o) === "Function" && ue.objName(ue.outer(o)) === params.class)
        fns.push(ue.objName(o));
    }
    console.log(`functions of ${params.class}: ${fns.sort().join(", ")}`);
  }
  if (params.object) {
    const o = ue.instances(params.object)[0];
    if (!o) return console.log(`no instance of ${params.object}`);
    console.log(`${o} ${ue.path(o)}`);
    if (params.props) {
      for (let c = ue.classOf(o); !c.isNull(); c = c.add(ue.layout.structSuper).readPointer()) {
        for (const p of ue.properties(c)) {
          let v;
          try {
            v = ue.readValue(o.add(p.offset), p);
          } catch (e) {
            v = `<${e.message}>`;
          }
          console.log(
            `  ${ue.objName(c)}.${p.name}: ${p.type} at 0x${p.offset.toString(16)} = ${v}`,
          );
        }
      }
    }
  }
  if (params.enum) {
    for (const o of ue.objects()) {
      if (ue.className(o) !== "Enum" || !ue.objName(o).includes(params.enum)) continue;
      const names = o.add(ue.layout.enumNames),
        data = names.readPointer(),
        n = names.add(8).readS32();
      const values = [];
      for (let i = 0; i < n; i++)
        values.push(`${ue.fname(data.add(i * 16))}=${data.add(i * 16 + 8).readS64()}`);
      console.log(`  ${ue.path(o)}: ${values.join(", ")}`);
    }
  }
  if (params.names) {
    for (const o of ue.objects()) {
      if (ue.className(o) === "Function" && ue.objName(o).includes(params.names))
        console.log(`  ${ue.funcName(o)}`);
    }
  }
}
