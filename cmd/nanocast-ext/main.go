// nanocast-ext is NanoCast's on-demand Raycast extension helper. The launcher
// starts one process per extension command (no JavaScript runtime ever lives
// in the launcher process).
package main

import (
	"os"

	"github.com/SergioJuniorCE/nanocast/internal/exthelper"
)

func main() {
	os.Exit(exthelper.Run(os.Args[1:]))
}
