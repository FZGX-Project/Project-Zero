# decomp-toolkit project config

`dtk dol config -o config.yml <data>/sys/main.dol <data>/sys/main.rel <data>/files/fze.*.rel`
(all RELs except `fze.sample.rel`, which only decrypts and links main.rel), then add per module
`symbols:`/`splits:` output paths and:

```yaml
skip_cfa_ranges:          # hand-written FP math with overlapping entry points (sqrt family)
- start: .text:0x8006D000
  end: .text:0x8006E200
write_asm: true
detect_objects: true
detect_strings: true
quick_analysis: false
```

Run dtk from the drive that holds the data (it drops the drive letter from absolute paths).
