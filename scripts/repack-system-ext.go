// 将原 system_ext 的元数据和 fsck.erofs 解出的文件内容合成 PAX 流。
// macOS 目录不保留 Android 的 UID、SELinux 和 capabilities，必须从原镜像读取。
package main

import (
	"archive/tar"
	"bytes"
	"encoding/binary"
	"fmt"
	"io"
	"log"
	"os"
	"os/exec"
	"path"
	"reflect"
	"time"
)

func check(err error) {
	if err != nil {
		log.Fatal(err)
	}
}

func u16(b []byte) int { return int(binary.LittleEndian.Uint16(b)) }
func u32(b []byte) int { return int(binary.LittleEndian.Uint32(b)) }
func u64(b []byte) int { return int(binary.LittleEndian.Uint64(b)) }

type image struct {
	data                      []byte
	block, meta, shared, root int
}

func openImage(name string) image {
	data, err := os.ReadFile(name)
	check(err)
	sb := data[1024:]
	if u32(sb) != 0xe0f5e1e2 {
		log.Fatal("无效的 EROFS 镜像 ", name)
	}
	block := 1 << sb[12]
	return image{data, block, u32(sb[40:]) * block, u32(sb[44:]) * block, u16(sb[14:])}
}

func (im image) attrs(off, count int) (map[string]string, int) {
	if count == 0 {
		return nil, off
	}
	prefix := [...]string{"", "user.", "system.posix_acl_access", "system.posix_acl_default", "trusted.", "lustre.", "security."}
	out := make(map[string]string)
	read := func(pos int) int {
		e := im.data[pos:]
		n := 4 + int(e[0])
		end := n + u16(e[2:])
		out[prefix[e[1]]+string(e[4:n])] = string(e[n:end])
		return (end + 3) &^ 3
	}
	// 共享属性索引以 4 字节为单位，索引表之后是 inode 独有的属性。
	pos := off + 12
	end := pos + 4*(count-1)
	for i := 0; i < int(im.data[off+4]); i++ {
		read(im.shared + u32(im.data[pos:])*4)
		pos += 4
	}
	for pos < end {
		pos += read(pos)
	}
	return out, end
}

func (im image) walk(name string, nid int, visit func(*tar.Header)) {
	off := im.meta + nid*32
	i := im.data[off:]
	format, mode := u16(i), u16(i[4:])
	size, uid, gid, isize := u32(i[8:]), u16(i[24:]), u16(i[26:]), 32
	if format&1 != 0 {
		size, uid, gid, isize = u64(i[8:]), u32(i[24:]), u32(i[28:]), 64
	}
	attrs, inline := im.attrs(off+isize, u16(i[2:]))
	h := &tar.Header{Name: name, Mode: int64(mode & 07777), Uid: uid, Gid: gid,
		Format: tar.FormatPAX, ModTime: time.Unix(1230768000, 0), Xattrs: attrs}
	if mode&0170000 == 0100000 {
		h.Typeflag, h.Size = tar.TypeReg, int64(size)
		visit(h)
		return
	}
	// 此镜像的目录和符号链接仅有平铺或内联尾块两种布局。
	layout := (format >> 1) & 7
	if layout != 0 && layout != 2 {
		log.Fatalf("%s 不支持的目录或链接布局 %d", name, layout)
	}
	var content []byte
	for pos := 0; pos < size; pos += im.block {
		start, length := u32(i[16:])*im.block+pos, min(im.block, size-pos)
		if layout == 2 && length < im.block {
			start = inline
		}
		content = append(content, im.data[start:start+length]...)
	}
	switch mode & 0170000 {
	case 0120000:
		h.Typeflag, h.Linkname = tar.TypeSymlink, string(content)
		visit(h)
	case 0040000:
		h.Typeflag = tar.TypeDir
		visit(h)
		for pos := 0; pos < size; pos += im.block {
			b := content[pos:min(pos+im.block, size)]
			for j, end := 0, u16(b[8:]); j < end; j += 12 {
				next := len(b)
				if j+12 < end {
					next = u16(b[j+20:])
				}
				child := string(bytes.TrimRight(b[u16(b[j+8:]):next], "\x00"))
				if child != "." && child != ".." {
					im.walk(path.Join(name, child), u64(b[j:]), visit)
				}
			}
		}
	default:
		log.Fatalf("%s 不支持的文件模式 %o", name, mode)
	}
}

func main() {
	if len(os.Args) != 4 {
		log.Fatal("用法 repack tar 原镜像 解包目录 | repack odm 原镜像 odm_sepolicy.cil | repack verify 原镜像 新镜像")
	}
	src := openImage(os.Args[2])
	switch os.Args[1] {
	case "odm":
		// 保留 v3 的 MSLg 和设备元数据，直接流式读取原镜像，不把 Android 标签交给宿主文件系统。
		policy, err := os.ReadFile(os.Args[3])
		check(err)
		const target = "etc/selinux/odm_sepolicy.cil"
		writer := tar.NewWriter(os.Stdout)
		src.walk(".", src.root, func(entry *tar.Header) {
			if entry.Name == target {
				return
			}
			check(writer.WriteHeader(entry))
			if entry.Typeflag == tar.TypeReg {
				reader := exec.Command("dump.erofs", "--cat", "--path=/"+entry.Name, os.Args[2])
				reader.Stdout, reader.Stderr = writer, os.Stderr
				check(reader.Run())
			}
		})
		check(writer.WriteHeader(&tar.Header{Name: target, Mode: 0644, Typeflag: tar.TypeReg,
			Size: int64(len(policy)), Format: tar.FormatPAX, ModTime: time.Unix(1230768000, 0),
			Xattrs: map[string]string{"security.selinux": "u:object_r:sepolicy_file:s0"}}))
		_, err = writer.Write(policy)
		check(err)
		check(writer.Close())
	case "tar":
		tw := tar.NewWriter(os.Stdout)
		src.walk(".", src.root, func(h *tar.Header) {
			check(tw.WriteHeader(h))
			if h.Typeflag == tar.TypeReg {
				f, err := os.Open(path.Join(os.Args[3], h.Name))
				check(err)
				_, err = io.Copy(tw, f)
				check(err)
				check(f.Close())
			}
		})
		check(tw.Close())
	case "verify":
		items := make(map[string]*tar.Header)
		src.walk(".", src.root, func(h *tar.Header) { items[h.Name] = h })
		count := len(items)
		dst := openImage(os.Args[3])
		dst.walk(".", dst.root, func(h *tar.Header) {
			if !reflect.DeepEqual(items[h.Name], h) {
				log.Fatal("元数据不一致 ", h.Name)
			}
			delete(items, h.Name)
		})
		if len(items) != 0 {
			log.Fatal("缺少路径 ", len(items))
		}
		fmt.Println("元数据一致", count)
	default:
		log.Fatal("未知操作 ", os.Args[1])
	}
}
