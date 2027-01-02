# The finished, signed firmware

One file for every board of a kind. GitHub builds it once per version, a person approves it, and it gets signed. What belongs to one board (id, certificates, broker, WiFi, APN, SIM PIN) isn't in it: the board keeps that in a record of its own, see [HyphenConnect](https://github.com/similie/hyphen-connect#one-firmware-for-many-boards).

You don't need any of this to build HyphenOS for your own boards. An own build works as it always did.

## What a board checks

| | Own build | Finished firmware |
| --- | --- | --- |
| Update over the air, signed file | taken | taken |
| Update over the air, file without a signature | taken | refused |
| Anything over USB | taken | taken |

An order to update always has to be signed with the key of the board, as before. For a signed file it also says which file it is, and the board checks, in this order:

1. **Before the download:** is this text signed with one of the keys in `include/system/firmware-keys.h`? Is it HyphenOS, for this kind of board? Does the board have its record?
2. **After the download:** are the size and the SHA-256 the signed ones? Always over the whole file, also when it came in several parts. Until then the chip can't start the new file.
3. **After the restart:** as with every update, the new firmware is on trial. When it can't reach the server within an hour, the board goes back to the one before.

When one of these fails, the board says why and goes on with the firmware it has. An older version is taken if it is signed, so that you can go back.

The chip's own Secure Boot is not used. It can't be undone on a board, and a lost key would make every board useless. Without it, whoever holds the board in their hands can put any firmware on it.

## What is signed

One line of text, with ECDSA on the curve P-256 and SHA-256:

```
hyphen-firmware-1 hyphen-os 0.2.0 t-pcie-sim7600 2278112 <sha256> <sha256>
```

That is the kind of text, the software, its version, the kind of board (`HYPHEN_BOARD` in `include/version.h`), the size and checksum of `firmware.bin`, and the checksum of the parts list. The parts list has one line for each file that USB needs: address, size, checksum and name.

In the order to update, the inner payload has two more fields than before: `file`, which is this line, and `fileSignature`, the signature in base64.

A release on GitHub has the single files, and one file `hyphen-os-<version>-<board>.json` with everything in it (`signed`, `signature`, `parts` and the `files` in base64). Check one with

```bash
python3 tools/firmware/firmware.py check hyphen-os-0.2.0-t-pcie-sim7600.json
```

## Set it up

You do this once. It needs two keys, so that losing one is no disaster: a daily one that GitHub can have used, and a spare one that nobody can reach.

### 1. The daily key, at AWS

The private part is made inside AWS KMS and never leaves it. It costs about one dollar a month.

1. Sign in to the AWS console with an account that may change IAM, and choose your region.
2. Open **CloudFormation, Create stack, With new resources (standard)**, choose **Upload a template file**, and take `tools/firmware/aws.yaml`.
3. Fill in the pages:

   | Page | Field | Value |
   | --- | --- | --- |
   | Specify stack details | Stack name | `hyphen-firmware` |
   | | Repository | `similie/hyphen-os`, or your own copy of it |
   | | GitHubIsKnown | `no`. Only `yes` if **IAM, Identity providers** lists `token.actions.githubusercontent.com` already |
   | Configure stack options | Tags | leave empty |
   | | Permissions, IAM role | leave empty, it then uses the rights of your own login |
   | | Everything else | leave as it is |
   | | I acknowledge that this template may create IAM resources | tick it |

   Then **Submit**, and wait for `CREATE_COMPLETE`. If it says that the identity provider exists already, delete the stack and do it again with **GitHubIsKnown** set to `yes`.
4. Open the tab **Outputs**. Copy the value next to `RoleForGitHub` (it starts with `arn:aws:iam::` and has `:role/` in it) and the one next to `Region`.
5. Open **KMS, Customer managed keys, hyphen-firmware, Public key** and copy the public key.

Nobody else in the account can sign with this key, not even an administrator, without changing the policy of the key first.

### 2. The spare key, with you

```bash
python3 tools/firmware/firmware.py key ~/hyphen-spare.key
```

It asks for a password and shows the public part. Put the file on two USB sticks, keep them in two places, keep the password somewhere else, and delete the file from the computer. Never put it on GitHub.

### 3. Tell the boards

Put both public keys into `include/system/firmware-keys.h` and commit that. They are not secret. A finished firmware doesn't build without a key in there.

### 4. Tell GitHub

In the settings of the repository, and before the workflow runs for the first time. If the environment is missing then, GitHub makes one by itself, and that one signs without asking anybody.

1. **Environments, New environment**, called `firmware`. Switch on **Required reviewers** and add yourself. Under **Deployment branches and tags** allow only `main`.
2. Add the secret `FIRMWARE_ROLE` with the value of `RoleForGitHub`, in this environment or for the whole repository. Both work: AWS only accepts the role from a job in this environment.
3. **Secrets and variables, Actions, Variables**: add `FIRMWARE_REGION` with the value of `Region`.

## Make a release

1. Change `BUILD_VERSION` in `include/version.h` and push to `main`.
2. The workflow **firmware** runs the tests and builds. Then it waits for you.
3. Look at its summary: version, size, checksum and commit. Choose **Review deployments** and approve.
4. It is signed, checked with the keys in `firmware-keys.h`, and released as `v<version>`.

## Without AWS

Leave out steps 1 and 4 above. The workflow then only builds. Download `built` from its page, and sign it with a key of your own:

```bash
python3 tools/firmware/firmware.py sign built ~/hyphen-spare.key
python3 tools/firmware/firmware.py pack built
```

The spare key works the same way when AWS or GitHub can't be reached.

## When a key is lost or stolen

1. Make a new key, and put its public part into `firmware-keys.h` in place of the old one.
2. Release a new version, signed with the key that is still good.
3. Update every board. From then on they no longer trust the old key.

Was the daily key stolen? Take the right to sign away first: delete the role at AWS, or the secret at GitHub.
